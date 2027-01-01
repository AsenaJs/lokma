#ifndef LOKMA_B3_INTERNAL_H
#define LOKMA_B3_INTERNAL_H
/// What the files of B3's core share among themselves and with the phases of B3, beyond border 2.1 (b3.h).
#include <stdio.h>
#include <stdlib.h>
#include "b3.h"
#include "air.h"

/// RELEASE_ASSERT: says where and ends the process.
#define B3_check(condition, what) ((condition) ? (void)0 : B3_unreachable(what))
_Noreturn static inline void B3_unreachable(const char *what)
{
    fprintf(stderr, "B3: %s\n", what);
#if defined(LOKMA_DFG_GATE_INTERCEPT_ABORT) && defined(DFG_GATE_H)
    DFGGate_leave("B3", what, 0);
#endif
    abort();
}

/// Families of opcodes for a switch without `default:`. `B3_CASES_LOAD:` stands for a case of each member; every opcode that is in no family is written by name.
#define B3_CASES_CONSTANT \
    case B3_Const32: case B3_Const64: case B3_ConstDouble: case B3_ConstFloat: case B3_Const128
#define B3_CASES_LOAD \
    case B3_Load8Z: case B3_Load8S: case B3_Load16Z: case B3_Load16S: case B3_Load
#define B3_CASES_STORE \
    case B3_Store8: case B3_Store16: case B3_Store
#define B3_CASES_ATOMIC \
    case B3_AtomicWeakCAS: case B3_AtomicStrongCAS: case B3_AtomicXchgAdd: case B3_AtomicXchgAnd: case B3_AtomicXchgOr: \
    case B3_AtomicXchgSub: case B3_AtomicXchgXor: case B3_AtomicXchg
#define B3_CASES_MEMORY_FILL \
    case B3_MemoryFill8: case B3_MemoryFill16: case B3_MemoryFill32: case B3_MemoryFill64: case B3_MemoryFill128
#define B3_CASES_COMPARE \
    case B3_Equal: case B3_NotEqual: case B3_LessThan: case B3_GreaterThan: case B3_LessEqual: case B3_GreaterEqual: case B3_Above: \
    case B3_Below: case B3_AboveEqual: case B3_BelowEqual: case B3_EqualOrUnordered
#define B3_CASES_DIVISION \
    case B3_Div: case B3_UDiv: case B3_Mod: case B3_UMod
#define B3_CASES_BINARY \
    case B3_Add: case B3_Sub: case B3_Mul: case B3_MulHigh: case B3_UMulHigh: case B3_FMax: case B3_FMin: case B3_BitAnd: \
    case B3_BitOr: case B3_BitXor: case B3_Shl: case B3_SShr: case B3_ZShr: case B3_RotR: case B3_RotL
#define B3_CASES_UNARY \
    case B3_Identity: case B3_Opaque: case B3_Neg: case B3_PurifyNaN: case B3_Clz: case B3_Abs: case B3_Ceil: case B3_Floor: \
    case B3_FTrunc: case B3_Sqrt: case B3_Depend
#define B3_CASES_CONVERSION \
    case B3_BitwiseCast: case B3_SExt8: case B3_SExt16: case B3_SExt8To64: case B3_SExt16To64: case B3_SExt32: case B3_ZExt32: \
    case B3_Trunc: case B3_IToD: case B3_IToF: case B3_FloatToDouble: case B3_DoubleToFloat
#define B3_CASES_CHECK_MATH \
    case B3_CheckAdd: case B3_CheckSub: case B3_CheckMul
#define B3_CASES_TERMINAL \
    case B3_Jump: case B3_Branch: case B3_Switch: case B3_EntrySwitch: case B3_Return: case B3_Oops
#define B3_CASES_VECTOR \
    case B3_VectorExtractLane: case B3_VectorReplaceLane: case B3_VectorDupElement: case B3_VectorSplat: case B3_VectorEqual: \
    case B3_VectorNotEqual: case B3_VectorLessThan: case B3_VectorLessThanOrEqual: case B3_VectorBelow: case B3_VectorBelowOrEqual: \
    case B3_VectorGreaterThan: case B3_VectorGreaterThanOrEqual: case B3_VectorAbove: case B3_VectorAboveOrEqual: case B3_VectorAdd: \
    case B3_VectorSub: case B3_VectorAddSat: case B3_VectorSubSat: case B3_VectorMul: case B3_VectorMulHigh: case B3_VectorMulLow: \
    case B3_VectorDotProduct: case B3_VectorDiv: case B3_VectorMin: case B3_VectorMax: case B3_VectorPmin: case B3_VectorPmax: \
    case B3_VectorNarrow: case B3_VectorNot: case B3_VectorAnd: case B3_VectorAndnot: case B3_VectorOr: case B3_VectorXor: \
    case B3_VectorShl: case B3_VectorShr: case B3_VectorAbs: case B3_VectorNeg: case B3_VectorPopcnt: case B3_VectorCeil: \
    case B3_VectorFloor: case B3_VectorTrunc: case B3_VectorTruncSat: case B3_VectorConvert: case B3_VectorConvertLow: \
    case B3_VectorNearest: case B3_VectorSqrt: case B3_VectorExtendLow: case B3_VectorExtendHigh: case B3_VectorPromote: \
    case B3_VectorDemote: case B3_VectorAnyTrue: case B3_VectorAllTrue: case B3_VectorAvgRound: case B3_VectorBitmask: \
    case B3_VectorBitwiseSelect: case B3_VectorExtaddPairwise: case B3_VectorMulSat: case B3_VectorSwizzle: case B3_VectorUnzipEven: \
    case B3_VectorUnzipOdd: case B3_VectorZipLower: case B3_VectorZipHigher: case B3_VectorTransposeEven: case B3_VectorTransposeOdd: \
    case B3_VectorReverse: case B3_VectorExtractPair: case B3_VectorRelaxedSwizzle: case B3_VectorRelaxedTruncSat: \
    case B3_VectorRelaxedMAdd: case B3_VectorRelaxedNMAdd: case B3_VectorRelaxedLaneSelect: case B3_VectorRelaxedMin: \
    case B3_VectorRelaxedMax: case B3_VectorRelaxedQ15Mulr: case B3_VectorRelaxedDotI8x16I7x16: \
    case B3_VectorRelaxedDotI8x16I7x16Add: case B3_VectorMulByElement

bool B3Opcode_hasVarArgs(B3Opcode opcode);
static inline bool B3Opcode_isLoad(B3Opcode o) { return o >= B3_Load8Z && o <= B3_Load; }
static inline bool B3Opcode_isStore(B3Opcode o) { return o >= B3_Store8 && o <= B3_Store; }
static inline bool B3Opcode_isAtomic(B3Opcode o) { return o >= B3_AtomicWeakCAS && o <= B3_AtomicXchg; }
static inline bool B3Opcode_isMemory(B3Opcode o) { return o >= B3_Load8Z && o <= B3_AtomicXchg; }
static inline bool B3Opcode_isCheck(B3Opcode o) { return o >= B3_CheckAdd && o <= B3_Check; }
static inline bool B3Opcode_isStackmap(B3Opcode o) { return o == B3_Patchpoint || B3Opcode_isCheck(o); }
static inline Width B3Type_width(B3Type t) { return t == B3_Int32 || t == B3_Float ? Width32 : t == B3_V128 ? Width128 : Width64; }
const char *B3Opcode_name(B3Opcode opcode);

/// The rep of a child of a stackmap; those behind the end of `reps` are ColdAny.
static inline B3ValueRep B3StackmapValue_rep(const B3StackmapValue *v, uint32_t i) { return i < v->reps.size ? v->reps.data[i] : B3ValueRep_make(B3ValueRep_ColdAny); }
/// Air::Code::pinRegister and requestCallArgAreaSizeInBytes: Air writes them, air.h does not name them yet.
void AirCode_pinRegister(AirCode *c, Reg reg);
void AirCode_requestCallArgAreaSizeInBytes(AirCode *c, uint32_t bytes);

typedef struct B3Printer { void (*print)(void *, const char *); void *data; } B3Printer;
void B3Printer_put(const B3Printer *out, const char *text);
void B3Printer_format(const B3Printer *out, const char *format, ...) __attribute__((format(printf, 2, 3)));
bool B3Effects_isAnything(const B3Effects *e);
void B3Printer_putRange(const B3Printer *out, B3HeapRange r);
void B3ValueRep_dump(const B3ValueRep *rep, const B3Printer *out);
/// Without the sign of percent; NULL for InvalidReg.
const char *B3Reg_name(Reg reg);
void B3Value_dump(const B3Value *v, const B3Printer *out);
void B3Effects_dump(const B3Effects *e, const B3Printer *out);
void B3Value_deepDump(const B3Value *v, const B3Procedure *p, bool isComplete, const B3Printer *out);
#endif
