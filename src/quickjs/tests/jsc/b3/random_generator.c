#include "B3Random.h"
#include <stdio.h>
#include <string.h>

static void execute(B3Procedure *p, B3Run *run, uint8_t *memory, uint64_t seed)
{
    B3Random_input(run, memory, seed);
    B3Interpreter_run(p, run);
    if (run->error)
        fprintf(stderr, "input %llu failed at step %llu: %s\n", (unsigned long long)seed, (unsigned long long)run->steps, run->error);
    B3_check(!run->error && run->numEvents, "invalid random procedure");
}

int main(void)
{
    enum { seeds = 2048, inputs = 4 };
    unsigned changed = 0;
    for (unsigned seed = 0; seed < seeds; seed++) {
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = B3Random_procedure(&arena, seed);
        B3Procedure *copy = B3Random_procedure(&arena, seed);
        B3_validate(p, NULL);
        B3_validate(copy, NULL);
        changed += B3_eliminateDeadCode(copy);
        B3_validate(copy, NULL);
        for (unsigned i = 0; i < inputs; i++) {
            uint64_t input = seed * 16 + i;
            B3Run before, after;
            uint8_t a[B3Random_memorySize], b[B3Random_memorySize];
            execute(p, &before, a, input);
            execute(copy, &after, b, input);
            if (!B3Run_isSame(&before, &after) || memcmp(a, b, sizeof a)) {
                fprintf(stderr, "mismatch for seed %u input %u\n", seed, i);
                return 1;
            }
        }
        Arena_end(&arena);
    }
    B3_check(changed, "no procedures changed");
    printf("%u seeds, %u comparisons, %u procedures changed by dead code elimination\n", seeds, seeds * inputs, changed);
}
