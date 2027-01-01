/// JavaScriptCore: b3/air/AirPhaseScope.cpp (BSD, two clauses). Written anew in C. Not here yet: the clock of a phase
/// (Options.logPhaseTimes), and the text from before the phase for a failure (verboseValidationFailure, off there, has no row in options.h).
#include "AirInternal.h"
#include "options.h"

#ifdef LOKMA_JIT_TESTS
static void printToStderr(void *data, const char *text)
{
    (void)data;
    fputs(text, stderr);
}
#endif

/// `name` is kept, not copied.
void AirPhaseScope_begin(AirCode *c, const char *name)
{
#ifdef LOKMA_JIT_TESTS
    if (Options.dumpAirGraphAtEachPhase) {
        fprintf(stderr, "Air after %s, before %s:\n", c->lastPhaseName, name);
        AirCode_dump(c, printToStderr, NULL);
    }
#endif
    c->dumpBefore = NULL;
    c->phaseName = name;
}

void AirPhaseScope_end(AirCode *c)
{
    c->lastPhaseName = c->phaseName;
#ifdef LOKMA_JIT_TESTS
    if (Options.validateGraphAtEachPhase)
        Air_validate(c, c->dumpBefore);
#endif
}
