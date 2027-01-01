/// JavaScriptCore: b3/B3PhaseScope.cpp, B3Common.cpp (BSD, two clauses). What stands around every phase, written anew in C.
#include "B3Internal.h"
#include "options.h"

#ifdef LOKMA_JIT_TESTS
static void toErrorOutput(void *data, const char *text)
{
    fputs(text, data);
}

typedef struct Text { Arena *arena; Vector(char) text; } Text;

static void toText(void *data, const char *piece)
{
    Text *t = data;
    for (; *piece; piece++)
        Vector_append(t->arena, &t->text, *piece);
}
#endif

void B3PhaseScope_begin(B3Procedure *p, const char *name)
{
#ifdef LOKMA_JIT_TESTS
    if (Options.dumpB3GraphAtEachPhase) {
        fprintf(stderr, "B3 after %s, before %s:\n", p->lastPhaseName, name);
        B3Procedure_dump(p, toErrorOutput, stderr);
    }
#endif
    struct B3Phase *phase = Arena_allocate(p->arena, sizeof *phase);
    phase->name = name;
    phase->outer = p->phase;
    p->phase = phase;
#ifdef LOKMA_JIT_TESTS
    if (Options.validateGraphAtEachPhase) {
        Text t = { .arena = p->arena };
        B3Procedure_dump(p, toText, &t);
        Vector_append(p->arena, &t.text, '\0');
        phase->dumpBefore = t.text.data;
    }
#endif
}

#ifdef LOKMA_JIT_TESTS
/// Dominators that a phase made wrong by changing an edge without B3Procedure_invalidateCFG().
static void checkDominators(B3Procedure *p)
{
    CFG cfg = B3Procedure_cfg(p);
    Dominators *fresh = Dominators_new(p->arena, &cfg);
    Vector_for(&p->blocks, a) {
        Vector_for(&p->blocks, b) {
            if (p->blocks.data[a] && p->blocks.data[b] && Dominators_strictlyDominates(fresh, a, b) != Dominators_strictlyDominates(p->dominators, a, b))
                B3_unreachable("dominators are old: a phase changed an edge without B3Procedure_invalidateCFG");
        }
    }
}
#endif

void B3PhaseScope_end(B3Procedure *p)
{
    struct B3Phase *phase = p->phase;
    p->phase = phase->outer;
    p->lastPhaseName = phase->name;
#ifdef LOKMA_JIT_TESTS
    if (!Options.validateGraphAtEachPhase)
        return;
    B3_validate(p, phase->dumpBefore);
    if (p->dominators)
        checkDominators(p);
#endif
}
