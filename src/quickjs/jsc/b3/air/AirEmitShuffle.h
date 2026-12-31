#ifndef LOKMA_AIR_EMIT_SHUFFLE_H
#define LOKMA_AIR_EMIT_SHUFFLE_H
/// JavaScriptCore: b3/air/AirEmitShuffle.h (BSD, two clauses). Written anew in C. Beside Air_createShuffle() and Air_emitShuffle() of air.h.
///
/// Rules for the pairs, as there: no place is written twice; no address stands on a register that is written; no pair that goes through general
/// registers writes memory that a pair for fractions reads (from memory to memory is one for general registers, also if a fraction lies there, and those go first); widths are 32, 64, and
/// 128 for fractions. A scratch is a register of the bank that is neither live before, nor a source, nor a target, or else a place in memory of the bank's whole width: two places in memory
/// are always right, registers are quicker.
#include "AirInternal.h"

/// moveFor(): Move32, Move, MoveFloat, MoveDouble, MoveVector.
AirOpcode Air_moveFor(Bank bank, Width width);
/// From memory to memory goes through general registers, but for 128 bits.
Bank AirShufflePair_bank(const AirShufflePair *pair);
/// ShufflePair::insts: this pair alone, before the allocation; may take a new name. Gives one or two instructions.
uint32_t AirShufflePair_insts(AirCode *c, const AirShufflePair *pair, B3Value *origin, AirInst into[2]);
/// emitShuffle() for pairs of both banks: first the general ones.
void Air_emitShuffleOfBothBanks(AirCode *c, const AirShufflePair *pairs, uint32_t count, const AirArg gpScratch[2], const AirArg fpScratch[2], B3Value *origin, AirInsertionSet *into, uint32_t at,
    uint32_t phase);
#endif
