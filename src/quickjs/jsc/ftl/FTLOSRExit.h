/// What the exits of FTL share among their files. After ftl/FTLOSRExit.h, FTLExitValue.h and FTLExitTimeObjectMaterialization.h of JavaScriptCore (two-clause BSD).
#ifndef LOKMA_FTL_OSR_EXIT_H
#define LOKMA_FTL_OSR_EXIT_H
#include "ftl.h"
#include <stdlib.h>

_Noreturn void FTL_exitFails(const char *rule, const char *file, int line);
#define FTL_REQUIRE(holds) ((holds) ? (void)0 : FTL_exitFails(#holds, __FILE__, __LINE__))

/// Memory that lives as long as the code.
static inline void *FTL_newZeroed(size_t bytes)
{
    void *p = calloc(1, bytes);
    FTL_REQUIRE(p);
    return p;
}

/// ExitValue::withLocalsOffset and ExitValue::dataFormat.
FTLExitValue FTLExitValue_withLocalsOffset(FTLExitValue v, int32_t offset);
DataFormat FTLExitValue_dataFormat(FTLExitValue v);

/// OSRExitValues::decode: one value for each operand, places already corrected by osrExitLocalsOffset.
void FTLOSRExitDescriptor_decodeValues(const FTLOSRExitDescriptor *d, const FTLJITCode *code, FTLExitValue *values);
static inline DFGOperandCounts FTLOSRExitDescriptor_counts(const FTLOSRExitDescriptor *d) { return (DFGOperandCounts){ d->numberOfArguments, d->numberOfLocals, d->numberOfTmps }; }

/// prepareOSRExitHandle: notes the exit and gives its number; its entrance is not there yet.
uint32_t FTLOSRExitDescriptor_prepareOSRExit(FTLOSRExitDescriptor *d, FTLState *s, ExitKind kind, DFGNodeOrigin origin, const B3StackmapGenerationParams *params, uint32_t dfgNodeIndex, uint32_t offset);
/// OSRExitStream: written once by FTL_link(), when all entrances are known.
void FTLJITCode_encodeOSRExits(FTLJITCode *code, FTLState *s);
FTLOSRExit FTLJITCode_osrExit(const FTLJITCode *code, uint32_t index);
uint32_t FTLJITCode_osrExitIndexForEntranceOffset(const FTLJITCode *code, uintptr_t offset);
/// Gives the number of places; `reps` may be NULL to ask for it alone.
uint32_t FTLJITCode_valueReps(const FTLJITCode *code, uint32_t valueRepsOffset, B3ValueRep *reps);
/// Copies descriptors, constants and objects that were never made out of the plan's arena.
void FTLJITCode_takeDescriptors(FTLJITCode *code, FTLState *s), FTLJITCode_freeDescriptors(FTLJITCode *code);
static inline bool FTLOSRExit_isGenericUnwindHandler(const FTLOSRExit *e) { return e->kind == ExitKind_GenericUnwind; }

/// FTL::saveAllRegisters and restoreAllRegisters (ftl/FTLSaveRestore.cpp): a word for each register by its number. Saving needs one free word at the stack pointer. The frame and the stack pointer are
/// written but never read back.
enum { FTL_registerBufferSize = 64 * 8 };
#if defined(__x86_64__) || defined(_M_X64)
enum { FTL_pushToSaveByteOffset = 8 };
#define pushToSave_r push_r
#define popToRestore_r pop_r
#else
enum { FTL_pushToSaveByteOffset = 16 };
#endif
void FTL_saveAllRegisters(MacroAssembler *jit, void *buffer), FTL_restoreAllRegisters(MacroAssembler *jit, void *buffer);
/// PromotedLocationDescriptor::neededForMaterialization: whether the birth of the object asks for this field.
bool FTL_isNeededForMaterialization(uint32_t location);
#endif
