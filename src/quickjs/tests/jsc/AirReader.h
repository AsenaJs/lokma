#ifndef LOKMA_AIR_READER_H
#define LOKMA_AIR_READER_H
/// Reads the text of AirCode_dump(), which is the one of the stock `bun` with BUN_JSC_dumpAirGraphAtEachPhase=1, back into an AirCode. For tests only.
#include "air.h"

/// Reads one code. `*text` stands on its first line and is moved behind the last line that belongs to it. NULL when something is not understood: `*error` then says what, and `*text` is
/// the line.
///
/// - `$5` stands for Imm, BitImm and FPImm32, `$0x5` for BigImm, BitImm64 and FPImm64, `(%rax)` for Addr and SimpleAddr: the first one with which the instruction is valid is taken. If none is,
///   the instruction stays as it is read, and the validator will say so.
/// - A special is a stand-in that prints its name and its line. Whoever asks it anything else gets its name and an end of the process: the text does not say what its operands are for
///   (our own description). AirReader_hasPatch() tells which codes have one.
/// - Origins are not in the text, and neither are pinned registers, the order of registers and fast names: they are those of a new AirCode. The number of names is the largest one, plus one.
/// - Callee saves have their finished offsets and no slot.
AirCode *AirReader_read(Arena *arena, const char **text, const char **error);
/// The next code of a whole output: `*text` moves behind the line "Air after ..., before ...:". False at the end.
bool AirReader_nextPhase(const char **text, char *after, char *before, size_t size);
bool AirReader_hasPatch(const AirCode *c);
#endif
