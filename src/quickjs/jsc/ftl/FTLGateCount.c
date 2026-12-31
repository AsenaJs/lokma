/// Our own test support for the compiler.
/// For the gate of the FTL: how often each code of the FTL was entered, and which exits were taken. With DFGNOTES=<file> a row for each at the end of the process.
#include "FTLGateCount.h"
#include "DFGPlan.h"
#include "B3ReduceStrength.h"
#include <stdio.h>
#include <stdlib.h>

typedef struct Row { struct Row *next; const void *owner; uint64_t entries; } Row;
static Row *rows;
static unsigned exitsByKind[256], compilesByLevel[4], savedRegisters, loops;
static void tell(void)
{
    const char *file = getenv("DFGNOTES");
    FILE *to = file ? fopen(file, "a") : NULL;
    if (!to)
        return;
    for (const Row *r = rows; r; r = r->next)
        fprintf(to, "%s\t%p\t%llu\t0\t\n", r->entries ? "FTL entered" : "FTL never entered", r->owner, (unsigned long long)r->entries);
    for (unsigned i = 0; i < 256; i++) {
        if (exitsByKind[i])
            fprintf(to, "FTL exit\t%s\t%u\t0\t\n", exitKindToString((ExitKind)i), exitsByKind[i]);
    }
    for (const B3Rule *r = __start_b3_rules; r < __stop_b3_rules; r++) {
        if (r->count)
            fprintf(to, "FTL rule\t%s\t%llu\t0\t\n", r->name, (unsigned long long)r->count);
    }
    for (unsigned i = 0; i < 4; i++) {
        if (compilesByLevel[i])
            fprintf(to, "FTL level\t%u\t%u\t0\t\n", i, compilesByLevel[i]);
    }
    if (loops)
        fprintf(to, "FTL into a loop\t\t%u\t0\t\n", loops);
    if (savedRegisters)
        fprintf(to, "FTL saved\t\t%u\t0\t\n", savedRegisters);
    fclose(to);
}
static bool FTLGate_isTold(void)
{
    static bool isRegistered;
    if (!isRegistered)
        atexit(tell);
    return isRegistered = true;
}
uint64_t *FTLGate_entries(const void *owner)
{
    (void)FTLGate_isTold();
    Row *r = calloc(1, sizeof *r);
    *r = (Row){ rows, owner, 0 };
    rows = r;
    return &r->entries;
}
void FTLGate_loop(void)
{
    (void)FTLGate_isTold();
    loops++;
}
void FTLGate_exit(unsigned kind) { __atomic_fetch_add(&exitsByKind[kind & 255], 1, __ATOMIC_RELAXED); }
void FTLGate_level(unsigned level, unsigned saved) { __atomic_fetch_add(&compilesByLevel[level & 3], 1, __ATOMIC_RELAXED), __atomic_fetch_add(&savedRegisters, saved, __ATOMIC_RELAXED); }
