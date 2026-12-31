#ifndef LOKMA_AIR_H
#define LOKMA_AIR_H
/// Border 2.2 of lokma-jit: Air, machine instructions with names in place of registers. JavaScriptCore: b3/air/Air*.h and AirOpcode.opcodes (BSD). Structure, names and rules are those, no line
/// is copied.
///
/// The opcodes with their operands, roles, widths and forms are the rows of opcodes.def (assembler.h), which stands for AirOpcode.opcodes. What opcode_generator.rb writes there as switches,
/// tools/air-opcodes.ts writes as tables: jsc/b3/air/AirOpcodeGenerated.c. AirInst_forEachArg(), AirInst_isValidForm(), AirInst_admitsStack() and Air_isValidFormStatic() read them.
#include "b3.h"

/// Air::Tmp, one number as in JavaScriptCore: 0 is none, 1 to 32 general registers, 33 and up general names; -1 to -32 registers for fractions, -33 and down names of those.
typedef int32_t AirTmp;
enum { AirTmp_registers = 32 };
static inline AirTmp AirTmp_gpTmpForIndex(uint32_t index) { return (AirTmp)(1 + AirTmp_registers + index); }
static inline AirTmp AirTmp_fpTmpForIndex(uint32_t index) { return -(AirTmp)(1 + AirTmp_registers + index); }
static inline AirTmp AirTmp_fromReg(Reg r) { return r < firstFPRIndex ? 1 + r : -(1 + (r - firstFPRIndex)); }
static inline bool AirTmp_isGP(AirTmp t) { return t > 0; }
static inline bool AirTmp_isFP(AirTmp t) { return t < 0; }
static inline bool AirTmp_isReg(AirTmp t) { return t && t >= -AirTmp_registers && t <= AirTmp_registers; }
static inline Reg AirTmp_reg(AirTmp t) { return (Reg)(t > 0 ? t - 1 : firstFPRIndex - 1 - t); }
/// A place in a table over both registers and names of one bank (AbsoluteTmpMapper).
static inline uint32_t AirTmp_absoluteIndex(AirTmp t) { return (uint32_t)(t > 0 ? t : -t) - 1; }
static inline AirTmp AirTmp_tmpForAbsoluteIndex(Bank bank, uint32_t index) { return bank == GP ? (AirTmp)(index + 1) : -(AirTmp)(index + 1); }

/// Air::StackSlot. A spill slot belongs to Air alone: nobody has its address, and a write of 32 bits into one of 8 bytes fills the upper half with zeros.
typedef enum AirStackSlotKind { StackSlotKind_Locked, StackSlotKind_Spill } AirStackSlotKind;
struct AirStackSlot { uint32_t index, byteSize; int32_t offsetFromFP; uint8_t kind; };
static inline bool AirStackSlot_isSpill(const AirStackSlot *s) { return s->kind == StackSlotKind_Spill; }
static inline uint32_t AirStackSlot_alignment(const AirStackSlot *s) { return s->byteSize <= 1 ? 1 : s->byteSize <= 2 ? 2 : s->byteSize <= 4 ? 4 : s->byteSize <= 8 ? 8 : 16; }

typedef struct AirSpecial AirSpecial;
typedef enum AirArgKind {
    AirArg_Invalid, AirArg_Tmp, AirArg_Imm, AirArg_BigImm, AirArg_BitImm, AirArg_BitImm64, AirArg_FPImm32, AirArg_FPImm64, AirArg_FPImm128,
    AirArg_SimpleAddr, AirArg_Addr, AirArg_ExtendedOffsetAddr, AirArg_Stack, AirArg_CallArg, AirArg_Index, AirArg_PreIndex, AirArg_PostIndex,
    AirArg_RelCond, AirArg_ResCond, AirArg_DoubleCond, AirArg_StatusCond, AirArg_Special, AirArg_WidthArg, AirArg_ZeroReg, AirArg_SIMDInfo
} AirArgKind;
/// Air encoding, translated to MacroAssembler::Extend at emission: how the index of an AirArg_Index is widened before it is shifted (arm64). None is 2 and not 0, so nobody makes an AirArg_Index without AirArg_index().
typedef enum AirArgExtend { AirArgExtend_ZExt32, AirArgExtend_SExt32, AirArgExtend_None } AirArgExtend;
/// Air::Arg, 32 bytes. Two are the same if all bytes are; `extend` is 0 for every kind but AirArg_Index. `scale` is the logarithm (Scale of assembler.h). `condition` holds a RelationalCondition,
/// ResultCondition, DoubleCondition or StatusCondition. AirArg_WidthArg: `value` is the number of bytes. AirArg_SIMDInfo: `scale` is the lane, `condition` the sign mode.
typedef struct AirArg {
    uint8_t kind, scale, condition, extend;
    AirTmp base, index;
    int32_t offset;
    union { int64_t value; AirStackSlot *slot; AirSpecial *special; uint64_t upper; };
    uint64_t lower;
} AirArg;
static inline AirArg AirArg_tmp(AirTmp t) { return (AirArg){ .kind = AirArg_Tmp, .base = t }; }
static inline AirArg AirArg_imm(int64_t v) { return (AirArg){ .kind = AirArg_Imm, .value = v }; }
static inline AirArg AirArg_bigImm(int64_t v) { return (AirArg){ .kind = AirArg_BigImm, .value = v }; }
static inline AirArg AirArg_addr(AirTmp base, int32_t offset) { return (AirArg){ .kind = AirArg_Addr, .base = base, .offset = offset }; }
/// `scale`: TimesOne to TimesEight.
static inline AirArg AirArg_index(AirTmp base, AirTmp index, int scale, int32_t offset, AirArgExtend extend) { return (AirArg){ .kind = AirArg_Index, .base = base, .index = index, .scale = (uint8_t)scale, .offset = offset, .extend = (uint8_t)extend }; }
_Static_assert(sizeof(AirArg) == 32 && AirArgExtend_None == 2, "compared by bytes");
static inline AirArg AirArg_stack(AirStackSlot *s, int32_t offset) { return (AirArg){ .kind = AirArg_Stack, .slot = s, .offset = offset }; }
static inline AirArg AirArg_callArg(int32_t offset) { return (AirArg){ .kind = AirArg_CallArg, .offset = offset }; }
static inline AirArg AirArg_bitImm(int64_t v) { return (AirArg){ .kind = AirArg_BitImm, .value = v }; }
static inline AirArg AirArg_bitImm64(int64_t v) { return (AirArg){ .kind = AirArg_BitImm64, .value = v }; }
static inline AirArg AirArg_fpImm32(int64_t v) { return (AirArg){ .kind = AirArg_FPImm32, .value = v }; }
static inline AirArg AirArg_fpImm64(int64_t v) { return (AirArg){ .kind = AirArg_FPImm64, .value = v }; }
static inline AirArg AirArg_fpImm128(uint64_t lower, uint64_t upper) { return (AirArg){ .kind = AirArg_FPImm128, .upper = upper, .lower = lower }; }
static inline AirArg AirArg_zeroReg(void) { return (AirArg){ .kind = AirArg_ZeroReg }; }
static inline AirArg AirArg_simpleAddr(AirTmp ptr) { return (AirArg){ .kind = AirArg_SimpleAddr, .base = ptr }; }
static inline AirArg AirArg_extendedOffsetAddr(int32_t offsetFromFP) { return (AirArg){ .kind = AirArg_ExtendedOffsetAddr, .base = AirTmp_fromReg(callFrameRegister), .offset = offsetFromFP }; }
static inline AirArg AirArg_preIndex(AirTmp base, int32_t offset) { return (AirArg){ .kind = AirArg_PreIndex, .base = base, .offset = offset }; }
static inline AirArg AirArg_postIndex(AirTmp base, int32_t offset) { return (AirArg){ .kind = AirArg_PostIndex, .base = base, .offset = offset }; }
static inline AirArg AirArg_relCond(RelationalCondition c) { return (AirArg){ .kind = AirArg_RelCond, .condition = (uint8_t)c }; }
static inline AirArg AirArg_resCond(ResultCondition c) { return (AirArg){ .kind = AirArg_ResCond, .condition = (uint8_t)c }; }
static inline AirArg AirArg_doubleCond(DoubleCondition c) { return (AirArg){ .kind = AirArg_DoubleCond, .condition = (uint8_t)c }; }
static inline AirArg AirArg_statusCond(StatusCondition c) { return (AirArg){ .kind = AirArg_StatusCond, .condition = (uint8_t)c }; }
static inline AirArg AirArg_special(AirSpecial *s) { return (AirArg){ .kind = AirArg_Special, .special = s }; }
static inline AirArg AirArg_widthArg(Width w) { return (AirArg){ .kind = AirArg_WidthArg, .value = (int64_t)1 << w }; }
static inline AirArg AirArg_simdInfo(uint8_t lane, uint8_t signMode) { return (AirArg){ .kind = AirArg_SIMDInfo, .scale = lane, .condition = signMode }; }

static inline bool AirArg_equals(const AirArg *a, const AirArg *b) { return !memcmp(a, b, sizeof *a); }
static inline bool AirArg_isTmp(const AirArg *a) { return a->kind == AirArg_Tmp; }
static inline bool AirArg_isReg(const AirArg *a) { return a->kind == AirArg_Tmp && AirTmp_isReg(a->base); }
static inline bool AirArg_isGPTmp(const AirArg *a) { return a->kind == AirArg_Tmp && AirTmp_isGP(a->base); }
static inline bool AirArg_isFPTmp(const AirArg *a) { return a->kind == AirArg_Tmp && AirTmp_isFP(a->base); }
static inline bool AirArg_isSomeImm(const AirArg *a) { return a->kind >= AirArg_Imm && a->kind <= AirArg_FPImm128; }
/// SimpleAddr, Addr, ExtendedOffsetAddr, Stack, CallArg, Index, PreIndex, PostIndex.
static inline bool AirArg_isMemory(const AirArg *a) { return a->kind >= AirArg_SimpleAddr && a->kind <= AirArg_PostIndex; }
/// Whether it lies in the frame of this code.
bool AirArg_isStackMemory(const AirArg *a);
static inline Width AirArg_width(const AirArg *a) { return (Width)__builtin_ctzll((uint64_t)a->value); }
/// Whether it can stand where a value of this bank is asked for. Memory can stand for both.
bool AirArg_isGP(const AirArg *a), AirArg_isFP(const AirArg *a);
static inline bool AirArg_isBank(const AirArg *a, Bank bank) { return bank == GP ? AirArg_isGP(a) : AirArg_isFP(a); }
/// Ambiguous for memory: GP.
static inline Bank AirArg_bank(const AirArg *a) { return AirArg_isGP(a) ? GP : FP; }
bool AirArg_isCompatibleBank(const AirArg *a, const AirArg *other);
bool AirArg_canRepresent(const AirArg *a, B3Type type);
bool AirArg_usesTmp(const AirArg *a, AirTmp tmp);
/// The predicates for what lowering and moveConstants put into an instruction. They differ: a number can be good for an addition and none for a mask.
bool AirArg_isValidImmForm(int64_t value), AirArg_isValidBitImmForm(int64_t value), AirArg_isValidBitImm64Form(int64_t value), AirArg_isValidFPImm16Form(int64_t value),
    AirArg_isValidFPImm32Form(int64_t value), AirArg_isValidFPImm64Form(int64_t value), AirArg_isValidFPImm128Form(uint64_t lower, uint64_t upper);
/// The width decides on arm64. Those without one take the width for right, as JavaScriptCore does if none is given: good for a check, not for choosing an instruction.
bool AirArg_isValidAddrForm(int64_t offset, Width width), AirArg_isValidIndexForm(int logScale, int64_t offset, Width width), AirArg_isValidIncrementIndexForm(int64_t offset);
bool AirArg_isValidForm(const AirArg *a), AirArg_isValidFormForWidth(const AirArg *a, Width width);

/// Whether a condition has an opposite (carry and overflow have none), and the opposite.
bool AirArg_isInvertible(const AirArg *a);
AirArg AirArg_inverted(const AirArg *a);

/// Air::Arg::Role. UseAddr is neither a use nor a def of the place, only its address is taken: the names inside of the address are uses (AirInst_forEachTmp). Early: at the boundary in front of the instruction. Late: at the one behind it. Cold: from the stack it is as good.
typedef enum AirArgRole { AirArg_Use, AirArg_ColdUse, AirArg_LateUse, AirArg_LateColdUse, AirArg_Def, AirArg_ZDef, AirArg_UseDef, AirArg_UseZDef, AirArg_EarlyDef, AirArg_EarlyZDef, AirArg_Scratch, AirArg_UseAddr } AirArgRole;
static inline AirArgRole AirArg_cooled(AirArgRole r) { return r == AirArg_Use ? AirArg_ColdUse : r == AirArg_LateUse ? AirArg_LateColdUse : r; }
static inline bool AirArg_isEarlyUse(AirArgRole r) { return r == AirArg_Use || r == AirArg_ColdUse || r == AirArg_UseDef || r == AirArg_UseZDef; }
static inline bool AirArg_isLateUse(AirArgRole r) { return r == AirArg_LateUse || r == AirArg_LateColdUse || r == AirArg_Scratch; }
static inline bool AirArg_isAnyUse(AirArgRole r) { return AirArg_isEarlyUse(r) || AirArg_isLateUse(r); }
static inline bool AirArg_isColdUse(AirArgRole r) { return r == AirArg_ColdUse || r == AirArg_LateColdUse; }
static inline bool AirArg_isEarlyDef(AirArgRole r) { return r == AirArg_EarlyDef || r == AirArg_EarlyZDef || r == AirArg_Scratch; }
static inline bool AirArg_isLateDef(AirArgRole r) { return r == AirArg_Def || r == AirArg_ZDef || r == AirArg_UseDef || r == AirArg_UseZDef; }
static inline bool AirArg_isAnyDef(AirArgRole r) { return AirArg_isEarlyDef(r) || AirArg_isLateDef(r); }
static inline bool AirArg_isZDef(AirArgRole r) { return r == AirArg_ZDef || r == AirArg_UseZDef || r == AirArg_EarlyZDef; }

/// Air::Inst. `opcode` is one of AirOpcode; up to three operands lie in it.
enum { AirInst_inlineArgs = 3 };
typedef struct AirInst {
    uint16_t opcode : 14;
    /// It may trap, or does something that its operands do not say.
    uint16_t effects : 1;
    uint16_t spill : 1;
    uint16_t numArgs;
    B3Value *origin;
    union { AirArg inlined[AirInst_inlineArgs]; AirArg *args; };
} AirInst;
static inline AirArg *AirInst_args(AirInst *i) { return i->numArgs > AirInst_inlineArgs ? i->args : i->inlined; }
void AirInst_setArgs(AirCode *c, AirInst *i, uint32_t count, const AirArg *args);
AirInst AirInst_make(AirCode *c, AirOpcode opcode, B3Value *origin, uint32_t count, const AirArg *args);
/// `AirInst_of(code, Air_Move, value, AirArg_tmp(a), AirArg_tmp(b))`
#define AirInst_of(code, opcode, origin, ...) AirInst_make((code), (opcode), (origin), (uint32_t)(sizeof((AirArg[]){ __VA_ARGS__ }) / sizeof(AirArg)), (AirArg[]){ __VA_ARGS__ })
/// A copy has operands of its own: a plain assignment shares a list of more than three.
AirInst AirInst_clone(AirCode *c, const AirInst *i);

/// Everything that asks an instruction about its operands goes through these two. `f` may change what it is given. The first gives each operand, the second each name or
/// register, also those inside of addresses: there they are an AirArg_Use of 64 bits (with AirArg_UseAddr of the width of the operand), and an AirArg_UseDef for PreIndex and PostIndex.
typedef void AirArgCallback(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width);
typedef void AirTmpCallback(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width);
void AirInst_forEachArg(AirInst *i, AirArgCallback *f, void *data);
void AirInst_forEachTmp(AirInst *i, AirTmpCallback *f, void *data);
void AirArg_forEachTmp(AirArg *a, AirArgRole role, Bank bank, Width width, AirTmpCallback *f, void *data);
/// The boundary between two instructions, each of which may be NULL: late uses of the first and early ones of the second; the same for defs.
void AirInst_forEachTmpUse(AirInst *previous, AirInst *next, AirTmpCallback *f, void *data), AirInst_forEachTmpDef(AirInst *previous, AirInst *next, AirTmpCallback *f, void *data);
void AirInst_forEachArgUse(AirInst *previous, AirInst *next, AirArgCallback *f, void *data), AirInst_forEachArgDef(AirInst *previous, AirInst *next, AirArgCallback *f, void *data);
/// With the registers that a Patch destroys beside its operands. `preserves64`: only the upper half of a register of 128 bits is lost.
typedef void AirClobberCallback(void *data, AirTmp tmp, AirArgRole role, Bank bank, Width width, bool preserves64);
void AirInst_forEachTmpDefWithExtraClobberedRegs(AirInst *previous, AirInst *next, AirClobberCallback *f, void *data);
/// Whether every operand is one that this processor takes here, with its registers and numbers.
bool AirInst_isValidForm(const AirInst *i);
/// isValidForm() with kinds only (AirArgKind): what lowering asks before it has the operands. Careful: false for a form that has a rule beside its kinds, and for a slot of the stack whose
/// address is wanted.
bool Air_isValidFormStatic(AirOpcode opcode, uint32_t count, const uint8_t *kinds);
#define Air_isValidFormOf(opcode, ...) Air_isValidFormStatic((opcode), (uint32_t)sizeof((uint8_t[]){ __VA_ARGS__ }), (uint8_t[]){ __VA_ARGS__ })
bool Air_isDefinitelyTerminal(AirOpcode opcode), Air_isReturn(AirOpcode opcode);
/// Whether an operand could be on the stack in place of a register. For a Patch the special is asked.
bool AirInst_admitsStack(AirInst *i, uint32_t argIndex);
bool AirInst_admitsExtendedOffsetAddr(AirInst *i, uint32_t argIndex);
bool AirInst_isTerminal(const AirInst *i), AirInst_hasNonArgEffects(const AirInst *i), AirInst_hasNonArgNonControlEffects(const AirInst *i), AirInst_hasArgEffects(const AirInst *i),
    AirInst_hasNonControlEffects(const AirInst *i);
/// For Air_padInterference.
typedef struct AirPaddingSummary { bool hasEarlyDef, hasLateUseOrDef; } AirPaddingSummary;
AirPaddingSummary AirInst_paddingSummary(AirInst *i);
void AirInst_reportUsedRegisters(AirInst *i, const RegisterSet *used);
RegisterSet AirInst_extraClobberedRegs(AirInst *i), AirInst_extraEarlyClobberedRegs(AirInst *i);
/// The number of a use that should get the register of the def, because the processor has two operands: UINT32_MAX if none.
uint32_t AirInst_shouldTryAliasingDef(AirInst *i);
Jump AirInst_generate(AirInst *i, MacroAssembler *jit, AirGenerationContext *context);

/// Air::Special: the opcode Patch asks its first operand. Three exist: patchpoints, checks (one for each hidden branch, number of operands and role), and calls of C.
typedef struct AirSpecialType {
    const char *name;
    void (*forEachArg)(AirSpecial *s, AirInst *i, AirArgCallback *f, void *data);
    bool (*isValid)(AirSpecial *s, AirInst *i);
    bool (*admitsStack)(AirSpecial *s, AirInst *i, uint32_t argIndex);
    bool (*admitsExtendedOffsetAddr)(AirSpecial *s, AirInst *i, uint32_t argIndex);
    uint32_t (*shouldTryAliasingDef)(AirSpecial *s, AirInst *i);
    void (*reportUsedRegisters)(AirSpecial *s, AirInst *i, const RegisterSet *used);
    Jump (*generate)(AirSpecial *s, AirInst *i, MacroAssembler *jit, AirGenerationContext *context);
    RegisterSet (*extraEarlyClobberedRegs)(AirSpecial *s, AirInst *i), (*extraClobberedRegs)(AirSpecial *s, AirInst *i);
    bool (*isTerminal)(AirSpecial *s, AirInst *i), (*hasNonArgEffects)(AirSpecial *s, AirInst *i), (*hasNonArgNonControlEffects)(AirSpecial *s, AirInst *i);
    /// The name in an instruction ("Patchpoint", without & and number), and the line in the list of specials.
    void (*dump)(const AirSpecial *s, void (*print)(void *, const char *), void *data), (*deepDump)(const AirSpecial *s, void (*print)(void *, const char *), void *data);
} AirSpecialType;
struct AirSpecial { const AirSpecialType *type; AirCode *code; uint32_t index; };
/// Code::addSpecial: gives it its code and number. `s` begins with an AirSpecial whose `type` is set, and lies in the arena.
AirSpecial *AirCode_addSpecial(AirCode *c, AirSpecial *s);
/// StackmapSpecial::RoleMode, for checks that write one of their operands: the exit needs the old value.
typedef enum B3StackmapSpecialRoleMode { RoleMode_SameAsRep, RoleMode_ForceLateUseUnlessRecoverable, RoleMode_ForceLateUse } B3StackmapSpecialRoleMode;
/// One of each for a code, made at the first question. For checks one for each CheckSpecial::Key: opcode and effects of the branch, number of its operands, role. The branch is the one that the Patch hides.
AirSpecial *AirCode_patchpointSpecial(AirCode *c);
AirSpecial *AirCode_checkSpecial(AirCode *c, AirOpcode branchOpcode, bool branchEffects, uint32_t numArgs, B3StackmapSpecialRoleMode role);
AirSpecial *AirCode_checkSpecialForBranch(AirCode *c, const AirInst *branch);
AirSpecial *AirCode_cCallSpecial(AirCode *c);
/// Whether a finished operand fits what was wanted, and what the generator is told of it.
bool B3StackmapSpecial_isArgValidForRep(const AirCode *c, const AirArg *arg, B3ValueRep rep);
B3ValueRep B3StackmapSpecial_repForArg(const AirCode *c, const AirArg *arg);

typedef struct AirBasicBlock AirBasicBlock;
typedef struct AirFrequentedBlock { AirBasicBlock *block; FrequencyClass frequency; } AirFrequentedBlock;
struct AirBasicBlock {
    uint32_t index;
    Arena *arena;
    double frequency;
    Vector(AirInst) insts;
    Vector(AirFrequentedBlock) successors;
    Vector(AirBasicBlock *) predecessors;
    /// What AirCode_cfg() hands to the algorithms of wtf_graph.h, filled anew at each question.
    Vector(uint32_t) cfgSuccessors, cfgPredecessors;
};
static inline AirInst *AirBasicBlock_append(AirBasicBlock *b, AirInst inst) { Vector_append(b->arena, &b->insts, inst); return &Vector_last(&b->insts); }
void AirBasicBlock_setSuccessor(AirBasicBlock *b, AirFrequentedBlock to), AirBasicBlock_setSuccessors(AirBasicBlock *b, AirFrequentedBlock taken, AirFrequentedBlock notTaken);
bool AirBasicBlock_addPredecessor(AirBasicBlock *b, AirBasicBlock *predecessor), AirBasicBlock_removePredecessor(AirBasicBlock *b, AirBasicBlock *predecessor),
    AirBasicBlock_replacePredecessor(AirBasicBlock *b, AirBasicBlock *from, AirBasicBlock *to), AirBasicBlock_replaceSuccessor(AirBasicBlock *b, AirBasicBlock *from, AirBasicBlock *to);

typedef void AirPrologueGenerator(MacroAssembler *jit, AirCode *code, AirGenerationContext *context, void *data);
struct AirCode {
    B3Procedure *proc;
    Arena *arena;
    /// A block that is gone leaves NULL.
    Vector(AirBasicBlock *) blocks;
    /// SparseCollection: one that was taken out leaves NULL.
    Vector(AirStackSlot *) stackSlots;
    /// Numbers of slots that were taken out; the last one is given first.
    Vector(uint32_t) freeStackSlots;
    Vector(AirSpecial *) specials;
    /// Of the core and of who lowers: AirCode_patchpointSpecial() and its neighbours.
    AirSpecial *theCCallSpecial, *thePatchpointSpecial;
    HashMap checkSpecials;
    uint32_t numGPTmps, numFPTmps;
    bool preserveB3Origins;
    /// Names that shall keep a register whatever happens: AirCode_isFastTmp().
    BitVector fastTmps;
    /// First those that a call destroys, then those of the callee: a short life takes no register that has to be saved.
    Vector(Reg) regsInPriorityOrder[2];
    RegisterSet mutableRegs, pinnedRegs, calleeSaveRegisters;
    uint32_t frameSize, callArgAreaSize;
    uint8_t optLevel;
    bool stackIsAllocated;
    /// Offsets as they were given, from the end of calleeSaveStackSlot; AirCode_calleeSaveRegisterAtOffsetList() has those from the frame pointer.
    RegisterAtOffsetList *calleeSaves;
    AirStackSlot *calleeSaveStackSlot;
    Vector(AirFrequentedBlock) entrypoints;
    Vector(Label) entrypointLabels;
    /// One for each entrypoint; at first each is AirCode_defaultPrologue.
    Vector(struct { AirPrologueGenerator *run; void *data; }) prologues;
    /// `phaseName`: the one that runs.
    const char *lastPhaseName, *phaseName;
    /// The text of the code before the phase that runs, if it is validated behind it.
    const char *dumpBefore;
    /// Level 0, from Air_prepareForGeneration() to Air_generateCode().
    struct GenerateAndAllocateRegisters *generateAndAllocateRegisters;
    /// Set by who wants the code printed: Air_generateCode() then walks over the blocks and writes down where each instruction lies.
    struct AirDisassembler *disassembler;
};
/// Code::Code(proc): also sets proc->code. The registers stand in their order, by chance with Options.airRandomizeRegs.
AirCode *AirCode_new(B3Procedure *proc);
void AirCode_setRegsInPriorityOrder(AirCode *c, Bank bank, uint32_t count, const Reg *regs), AirCode_pinRegister(AirCode *c, Reg reg);
void AirCode_requestCallArgAreaSizeInBytes(AirCode *c, uint32_t bytes), AirCode_setFrameSize(AirCode *c, uint32_t bytes);
static inline void AirCode_addFastTmp(AirCode *c, AirTmp tmp) { BitVector_set(c->arena, &c->fastTmps, AirTmp_absoluteIndex(tmp) * 2 + AirTmp_isFP(tmp)); }
static inline bool AirCode_isFastTmp(const AirCode *c, AirTmp tmp) { return BitVector_get(&c->fastTmps, AirTmp_absoluteIndex(tmp) * 2 + AirTmp_isFP(tmp)); }
/// Before lowerEntrySwitch there is one entrypoint, block 0, and `entrypoints` is empty.
void AirCode_setNumEntrypoints(AirCode *c, uint32_t count), AirCode_setEntrypoints(AirCode *c, uint32_t count, const AirFrequentedBlock *blocks);
bool AirCode_isEntrypoint(const AirCode *c, const AirBasicBlock *block);
/// NULL behind the last one.
AirBasicBlock *AirCode_findNextBlock(const AirCode *c, const AirBasicBlock *block);
void AirCode_setCalleeSaveRegisterAtOffsetList(AirCode *c, RegisterAtOffsetList *list, AirStackSlot *slot);
RegisterAtOffsetList *AirCode_calleeSaveRegisterAtOffsetList(const AirCode *c);
#define AirCode_forEachBlock(c, block) for (AirBasicBlock *block = AirCode_findNextBlock((c), NULL); block; block = AirCode_findNextBlock((c), block))
AirBasicBlock *AirCode_addBlock(AirCode *c, double frequency);
AirStackSlot *AirCode_addStackSlot(AirCode *c, uint64_t bytes, AirStackSlotKind kind);
void AirCode_removeStackSlot(AirCode *c, AirStackSlot *slot);
static inline AirTmp AirCode_newTmp(AirCode *c, Bank bank) { return bank == GP ? AirTmp_gpTmpForIndex(c->numGPTmps++) : AirTmp_fpTmpForIndex(c->numFPTmps++); }
void AirCode_setPrologueForEntrypoint(AirCode *c, uint32_t entrypoint, AirPrologueGenerator *run, void *data);
void AirCode_defaultPrologue(MacroAssembler *jit, AirCode *code, AirGenerationContext *context, void *data);
void AirCode_emitEpilogue(AirCode *c, MacroAssembler *jit);
CFG AirCode_cfg(AirCode *c);
void AirCode_resetReachability(AirCode *c);

/// InsertionSet, and PhaseInsertionSet with an order between those of the same place.
typedef struct AirInsertionSet { AirCode *code; Vector(struct { uint32_t index, phase; AirInst inst; }) insertions; } AirInsertionSet;
void AirInsertionSet_insertInst(AirInsertionSet *s, uint32_t index, uint32_t phase, AirInst inst);
void AirInsertionSet_execute(AirInsertionSet *s, AirBasicBlock *block);

typedef struct AirLatePath { B3Origin origin; void (*run)(MacroAssembler *jit, AirGenerationContext *context, void *data); void *data; } AirLatePath;
struct AirGenerationContext {
    AirCode *code;
    Vector(AirLatePath) latePaths;
    Label *blockLabels;
    bool *isBound;
    JumpList *blockJumps;
    AirBasicBlock *currentBlock, *nextBlock;
    uint32_t indexInBlock;
};

/// Tmp::absoluteIndexEnd, linearIndexEnd and LinearlyIndexed: one numbering for both banks, first the general one.
static inline uint32_t AirTmp_absoluteIndexEnd(const AirCode *c, Bank bank) { return AirTmp_registers + (bank == GP ? c->numGPTmps : c->numFPTmps); }
static inline uint32_t AirTmp_linearIndexEnd(const AirCode *c) { return AirTmp_absoluteIndexEnd(c, GP) + AirTmp_absoluteIndexEnd(c, FP); }
static inline uint32_t AirTmp_linearIndex(const AirCode *c, AirTmp t) { return AirTmp_absoluteIndex(t) + (AirTmp_isGP(t) ? 0 : AirTmp_absoluteIndexEnd(c, GP)); }
static inline AirTmp AirTmp_tmpForLinearIndex(const AirCode *c, uint32_t index)
{
    uint32_t end = AirTmp_absoluteIndexEnd(c, GP);
    return index < end ? AirTmp_tmpForAbsoluteIndex(GP, index) : AirTmp_tmpForAbsoluteIndex(FP, index - end);
}

/// UseCounts, by bank and absolute index. A block that only rare edges reach counts Options.rareBlockPenalty times. `constants` and `fpConstantWidths` are good where isConstDef says so; one of the
/// general bank stands in word 0. All results here and below lie in `arena`, which may be one of the phase.
typedef struct AirUseCounts { float *warmUsesAndDefs[2]; BitVector isConstDef[2]; uint64_t (*constants[2])[2]; uint8_t *fpConstantWidths; } AirUseCounts;
void AirUseCounts_compute(Arena *arena, AirCode *c, AirUseCounts *counts);
/// TmpWidth: `use` is how much of a name is ever read, `def` how much of it can be other than zero.
typedef struct AirWidths { uint8_t use, def; } AirWidths;
typedef struct AirTmpWidth { Vector(AirWidths) of[2]; } AirTmpWidth;
void AirTmpWidth_recompute(Arena *arena, AirCode *c, AirTmpWidth *widths);
static inline AirWidths AirTmpWidth_widths(const AirTmpWidth *w, AirTmp tmp) { return w->of[AirTmp_isGP(tmp) ? GP : FP].data[AirTmp_absoluteIndex(tmp)]; }
static inline Width AirTmpWidth_useWidth(const AirTmpWidth *w, AirTmp tmp) { return (Width)AirTmpWidth_widths(w, tmp).use; }
static inline Width AirTmpWidth_defWidth(const AirTmpWidth *w, AirTmp tmp) { return (Width)AirTmpWidth_widths(w, tmp).def; }
/// How many bits have to be kept: the upper ones are either never read or always zero.
static inline Width AirTmpWidth_width(const AirTmpWidth *w, AirTmp tmp) { AirWidths both = AirTmpWidth_widths(w, tmp); return (Width)(both.use < both.def ? both.use : both.def); }
static inline Width AirTmpWidth_requiredWidth(const AirTmpWidth *w, AirTmp tmp) { AirWidths both = AirTmpWidth_widths(w, tmp); return (Width)(both.use > both.def ? both.use : both.def); }
/// Also for a name that came after the last recompute.
void AirTmpWidth_setWidths(Arena *arena, AirTmpWidth *w, AirTmp tmp, Width use, Width def);
/// analyzeCode(): both in one walk over the instructions. NULL for one that is not wanted.
void Air_analyzeCode(Arena *arena, AirCode *c, AirTmpWidth *widths, AirUseCounts *counts);
/// Liveness of names and registers of one bank by AirTmp_absoluteIndex, or of both by AirTmp_linearIndex. LivenessLocalCalc works on them; the code may not change while it does. Clobbers of a
/// Patch are no defs here.
Liveness *AirLiveness_newForTmps(Arena *arena, AirCode *c, Bank bank), *AirLiveness_newForUnifiedTmps(Arena *arena, AirCode *c);
/// StackSlotActions: all mentions of slots, in one walk. `actions` of a block are sorted by boundary, so the group of the last boundary is the end of the list. `killCandidates`: instructions that do
/// nothing but write spill slots late. `moveSites`: moves from one spill slot to another of the same size.
typedef enum AirStackSlotActionKind { AirStackSlotAction_Use, AirStackSlotAction_EarlyDef, AirStackSlotAction_LateDef } AirStackSlotActionKind;
typedef struct AirStackSlotAction { uint32_t boundary, slotIndex; uint8_t kind; bool isSpill; } AirStackSlotAction;
typedef struct AirStackSlotMoveSite { uint32_t instIndex, src, dst; } AirStackSlotMoveSite;
typedef struct AirStackSlotActions {
    AirCode *code;
    Vector(AirStackSlotAction) actions;
    Vector(uint32_t) killCandidates;
    Vector(AirStackSlotMoveSite) moveSites;
    struct { uint32_t actionStart, actionEnd, killStart, killEnd, moveStart, moveEnd; } *blocks;
    bool sawUselessMove;
} AirStackSlotActions;
AirStackSlotActions *AirStackSlotActions_new(Arena *arena, AirCode *c, bool coalesceSpillSlots);
/// Whether it moves a whole spill slot into another one, and whether into itself.
bool AirInst_isCoalescableStackMove(const AirInst *i, bool coalesceSpillSlots), AirInst_isUselessStackMove(const AirInst *i, bool coalesceSpillSlots);
/// By the number of the slot. There is no LivenessLocalCalc: walk the actions with Liveness_makeWorkset().
Liveness *AirLiveness_newForStackSlots(Arena *arena, AirStackSlotActions *actions);
/// Liveness after the allocation, two words for each block. RegLiveness::LocalCalc: `live` begins at the tail; behind execute(i) it is what lives in front of instruction i.
typedef struct AirRegActions { RegisterSet use, def; } AirRegActions;
typedef struct AirRegLiveness { RegisterSet *atHead, *atTail; AirRegActions **actions; } AirRegLiveness;
void AirRegLiveness_compute(Arena *arena, AirCode *c, AirRegLiveness *l);
typedef struct AirRegLocalCalc { const AirRegActions *actions; RegisterSet live; } AirRegLocalCalc;
static inline AirRegLocalCalc AirRegLocalCalc_begin(const AirRegLiveness *l, const AirBasicBlock *block) { return (AirRegLocalCalc){ l->actions[block->index], l->atTail[block->index] }; }
static inline void AirRegLocalCalc_execute(AirRegLocalCalc *l, uint32_t instIndex)
{
    RegisterSet defs = l->actions[instIndex + 1].def;
    l->live.bits = (l->live.bits & ~defs.bits) | l->actions[instIndex].use.bits;
    l->live.upper = (l->live.upper & ~(defs.bits | defs.upper)) | l->actions[instIndex].use.upper;
}
static inline bool AirRegLocalCalc_isLive(const AirRegLocalCalc *l, Reg reg) { return l->live.bits & RegisterSet_bit(reg); }
/// For who works on the allocator: each instruction with the registers that live in front of it. Test builds only.
void Air_logRegisterPressure(AirCode *c, void (*print)(void *, const char *), void *data);

/// Several moves at once, before the allocation as the instruction Shuffle, after it as a row of moves and swaps.
typedef struct AirShufflePair { AirArg from, to; Width width; } AirShufflePair;
AirInst Air_createShuffle(AirCode *c, B3Value *origin, const AirShufflePair *pairs, uint32_t count);
void Air_emitShuffle(AirCode *c, const AirShufflePair *pairs, uint32_t count, const AirArg scratch[2], Bank bank, B3Value *origin, AirInsertionSet *into, uint32_t at, uint32_t phase);

/// Where C wants its arguments.
uint32_t Air_computeCCallingConvention(AirCode *c, B3CCallValue *call, AirArg *into);

/// The phases, in the order of AirGenerate.cpp.
void AirPhaseScope_begin(AirCode *c, const char *name), AirPhaseScope_end(AirCode *c);
bool Air_simplifyCFG(AirCode *c);
bool Air_eliminateDeadCode(AirCode *c);
void Air_allocateRegistersByGreedy(AirCode *c);
void Air_lowerAfterRegAlloc(AirCode *c);
void Air_fixObviousSpills(AirCode *c);
void Air_allocateStackByGraphColoring(AirCode *c);
void Air_lowerStackArgs(AirCode *c);
bool Air_reportUsedRegisters(AirCode *c);
void Air_fixPartialRegisterStalls(AirCode *c);
bool Air_lowerEntrySwitch(AirCode *c);
void Air_optimizePairedLoadStore(AirCode *c);
void Air_optimizeBlockOrder(AirCode *c);
/// Used inside of phases.
void Air_padInterference(AirCode *c), Air_handleCalleeSaves(AirCode *c), Air_breakCriticalEdges(AirCode *c), Air_ensureDedicatedLoopEntryExitBlocks(AirCode *c), Air_fixSpillsAfterTerminals(AirCode *c);
void Air_validate(AirCode *c, const char *dumpBefore);
/// The text that the stock `bun` prints with BUN_JSC_dumpAirGraphAtEachPhase=1. What it leaves out: port-2-ftl-b3.md, section 10.1.
const char *AirOpcode_name(AirOpcode opcode);
void AirTmp_dump(AirTmp tmp, void (*print)(void *, const char *), void *data), AirArg_dump(const AirArg *a, void (*print)(void *, const char *), void *data);
void AirInst_dump(const AirInst *i, void (*print)(void *, const char *), void *data), AirBasicBlock_deepDump(const AirBasicBlock *b, void (*print)(void *, const char *), void *data);
void AirCode_dump(const AirCode *c, void (*print)(void *, const char *), void *data);
void Air_prepareForGeneration(AirCode *c);
/// With registers given: writes the code. Two ways to the same bytes, as there: a chain of tail calls, one function for each opcode (Options.useAirTailCallCodeGenerator, on by default), and the
/// walk over blocks with a switch, which is taken with a disassembler. At level 0 the registers are chosen while it writes.
void Air_generateCode(AirCode *c, MacroAssembler *jit);
void Air_generateAndAllocateRegisters(AirCode *c, MacroAssembler *jit);
#endif
