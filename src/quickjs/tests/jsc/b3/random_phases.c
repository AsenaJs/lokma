/// Random procedures through each phase of the small optimizations of B3 and another part alone, as they are built and behind fixSSA, and through all of them in the order of B3Generate.cpp. Before and after each phase
/// the interpreter has to see the same on four inputs, and the validator stands behind each. Arguments: first seed, number of seeds. VERBOSE=1 with one seed prints everything.
#include "B3PhaseTable.h"
#include "B3Random.h"

enum { numInputs = 4 };
static uint32_t changed[numB3TestPhases], ran[numB3TestPhases];
static uint64_t events;

static void toErrorOutput(void *data, const char *text)
{
    fputs(text, data);
}

static void runAll(B3Procedure *p, uint64_t seed, B3Run *runs, bool verbose)
{
    for (uint32_t i = 0; i < numInputs; i++) {
        uint8_t memory[B3Random_memorySize];
        B3Random_input(&runs[i], memory, seed * 16 + i);
        runs[i].verbose = verbose;
        B3Interpreter_run(p, &runs[i]);
    }
}

static bool step(B3Procedure *p, uint64_t seed, uint32_t phase, const B3Run *before, const char *way)
{
    bool verbose = getenv("VERBOSE");
    if (verbose) {
        fprintf(stderr, "in front of %s (%s):\n", B3TestPhases[phase].name, way);
        B3Procedure_dump(p, toErrorOutput, stderr);
    }
    changed[phase] += B3TestPhases[phase].run(p);
    ran[phase]++;
    if (verbose) {
        fprintf(stderr, "behind it:\n");
        B3Procedure_dump(p, toErrorOutput, stderr);
    }
    B3_validate(p, NULL);
    B3Run after[numInputs];
    runAll(p, seed, after, verbose);
    for (uint32_t i = 0; i < numInputs; i++) {
        if (B3Run_isSame(&before[i], &after[i]))
            continue;
        printf("seed %llu, input %u, %s (%s): %s%s%u events, then %u\n", (unsigned long long)seed, i, B3TestPhases[phase].name, way,
            after[i].error ? after[i].error : "another trace", after[i].at ? " at a value; " : "; ", before[i].numEvents, after[i].numEvents);
        return false;
    }
    return true;
}

static uint32_t phaseCalled(const char *name)
{
    uint32_t i = 0;
    while (strcmp(B3TestPhases[i].name, name))
        i++;
    return i;
}

static bool trySeed(uint64_t seed)
{
    static const char *const all[] = { "fixSSA", "hoistLoopInvariantValues", "eliminateCommonSubexpressions", "eliminateDeadCode", "inferSwitches", "duplicateTails", "fixSSA",
        "foldPathConstants", "hoistLoopInvariantValues", "eliminateCommonSubexpressions", "pureCSE", "eliminateDeadCode" };
    B3Run before[numInputs];
    bool isRight = true;
    for (uint32_t way = 0; way < 2 * numB3TestPhases + 1 && isRight; way++) {
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = B3Random_procedure(&arena, seed);
        AirCode_new(p);
        if (!way) {
            B3_validate(p, NULL);
            runAll(p, seed, before, getenv("VERBOSE"));
            for (uint32_t i = 0; i < numInputs && isRight; i++) {
                events += before[i].numEvents;
                if (before[i].error) {
                    printf("seed %llu: the generator: %s\n", (unsigned long long)seed, before[i].error);
                    isRight = false;
                }
            }
            for (uint32_t i = 0; i < sizeof all / sizeof *all && isRight; i++)
                isRight = step(p, seed, phaseCalled(all[i]), before, "all in order");
        } else {
            uint32_t phase = (way - 1) / 2;
            if (way % 2)
                B3_fixSSA(p);
            B3Procedure_resetValueOwners(p);
            isRight = step(p, seed, phase, before, way % 2 ? "behind fixSSA" : "with variables");
        }
        Arena_end(&arena);
    }
    return isRight;
}

int main(int argc, char **argv)
{
    uint64_t first = argc > 1 ? strtoull(argv[1], NULL, 0) : 1, count = argc > 2 ? strtoull(argv[2], NULL, 0) : 3000;
    uint32_t wrong = 0;
    for (uint64_t seed = first; seed < first + count && wrong < 8; seed++)
        wrong += !trySeed(seed);
    for (uint32_t i = 0; i < numB3TestPhases; i++)
        printf("%-32s ran %6u times, changed %6u\n", B3TestPhases[i].name, ran[i], changed[i]);
    printf("%llu seeds, %llu events in the first runs, %u wrong\n", (unsigned long long)count, (unsigned long long)events, wrong);
    return wrong != 0;
}
