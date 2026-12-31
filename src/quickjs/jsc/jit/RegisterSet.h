/// jit/RegisterSet.h, RegisterAtOffset.h, RegisterAtOffsetList.h (BSD, two clauses): what `assembler.h` does not name. A set is two words, so all of these are cheap and by value.
#ifndef LOKMA_REGISTER_SET_H
#define LOKMA_REGISTER_SET_H
#include "assembler.h"

static inline bool Reg_isGPR(Reg reg) { return reg < firstFPRIndex; }
static inline bool RegisterSet_contains(RegisterSet set, Reg reg) { return reg != InvalidReg && (set.bits & RegisterSet_bit(reg)); }
/// add(reg, IgnoreVectors): the lower 64 bits of a floating point register.
static inline void RegisterSet_add(RegisterSet *set, Reg reg) { if (reg != InvalidReg) set->bits |= RegisterSet_bit(reg); }
static inline void RegisterSet_remove(RegisterSet *set, Reg reg) { if (reg != InvalidReg) set->bits &= ~RegisterSet_bit(reg), set->upper &= ~RegisterSet_bit(reg); }
static inline RegisterSet RegisterSet_merge(RegisterSet a, RegisterSet b) { return (RegisterSet){ a.bits | b.bits, a.upper | b.upper }; }
static inline RegisterSet RegisterSet_filter(RegisterSet a, RegisterSet b) { return (RegisterSet){ a.bits & b.bits, a.upper & b.upper }; }
static inline RegisterSet RegisterSet_exclude(RegisterSet a, RegisterSet b) { return (RegisterSet){ a.bits & ~b.bits, a.upper & ~b.upper }; }
static inline uint32_t RegisterSet_numberOfSetRegisters(RegisterSet set) { return (uint32_t)__builtin_popcountll(set.bits); }
static inline uint32_t RegisterSet_byteSizeOfSetRegisters(RegisterSet set) { return 8 * (uint32_t)(__builtin_popcountll(set.bits) + __builtin_popcountll(set.upper)); }
/// forEach, from the lowest index up.
#define RegisterSet_for(set, reg) for (uint64_t RegisterSet_left_ = (set).bits; RegisterSet_left_; RegisterSet_left_ = 0) \
    for (Reg reg; RegisterSet_left_ && ((reg = (Reg)__builtin_ctzll(RegisterSet_left_)), true); RegisterSet_left_ &= RegisterSet_left_ - 1)

RegisterSet RegisterSet_stackRegisters(void), RegisterSet_runtimeTagRegisters(void), RegisterSet_specialRegisters(void), RegisterSet_stubUnavailableRegisters(void), RegisterSet_macroClobberedFPRs(void),
    RegisterSet_argumentGPRs(void), RegisterSet_argumentFPRs(void), RegisterSet_allRegisters(void), RegisterSet_allScalarRegisters(void);

/// FramePointerBased: the area ends at the frame pointer, so the offsets are negative. ZeroBased: it begins at 0.
typedef enum OffsetBaseType { FramePointerBased, ZeroBased } OffsetBaseType;
RegisterAtOffsetList *RegisterAtOffsetList_new(Arena *arena, RegisterSet set, OffsetBaseType base);
/// NULL if `reg` is not in the list.
const RegisterAtOffset *RegisterAtOffsetList_find(const RegisterAtOffsetList *list, Reg reg);
uint32_t RegisterAtOffsetList_sizeOfAreaInBytes(const RegisterAtOffsetList *list);
/// Constants of the process. The first has the order of VMEntryRecord.calleeSaveRegistersBuffer and begins at 0, the others end at the frame pointer.
const RegisterAtOffsetList *RegisterSet_vmCalleeSaveRegisterOffsets(void);
const RegisterAtOffsetList *RegisterAtOffsetList_llintBaselineCalleeSaveRegisters(void), *RegisterAtOffsetList_dfgCalleeSaveRegisters(void);
#endif
