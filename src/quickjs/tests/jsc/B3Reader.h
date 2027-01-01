#ifndef LOKMA_B3_READER_H
#define LOKMA_B3_READER_H
/// Reads the text of B3Procedure_dump(), which is the one of the stock `bun` with BUN_JSC_dumpB3GraphAtEachPhase=1, back into a procedure. For tests only.
#include "b3.h"

/// Reads one procedure. `*text` stands on the line "Opt Level: " and is moved behind the last line that belongs to it. NULL when something is not understood: `*error` then
/// says what, and `*text` is the line.
///
/// - Origins become texts (B3Reader_originPrinter prints them again), a generator becomes its address in `generatorData`, and calling it ends the process.
/// - Slots stand in an AirCode that has nothing else.
/// - Numbers that no value has are free in B3Procedure.freeValues, the lowest is given first. In which order JavaScriptCore would give them, the text does not say.
/// - What the text leaves out is empty (our own description). With the lines of `isComplete` clobbers, used registers and fast constants are read too.
B3Procedure *B3Reader_read(Arena *arena, const char **text, const char **error);
/// The next procedure of a whole output: `*text` moves to its line "Opt Level: ". `name` is what stands between "after " and ", before". False at the end.
bool B3Reader_nextPhase(const char **text, char *after, char *before, size_t size);
void B3Reader_originPrinter(const void *frontendData, B3Origin origin, void (*print)(void *, const char *), void *data);
/// Lines that only Bun's fork prints, or that hold an address of the machine: not read, and to be left out before texts are compared.
bool B3Reader_isForeignLine(const char *line);
#endif
