/// evaluate.h compiled with nothing of the engine: only what stands in wall.h. Whoever lets the evaluator look at a value, a layout or a class past the wall is stopped here by
/// the compiler. The doors have no walls behind them in this program, so it is not run.
#define PLANS_DOOR extern __attribute__((weak))
#include "../plans/evaluate.h"
#include <stddef.h>
#include <stdio.h>

#if defined(JS_VALUE_GET_OBJ) || defined(JS_VALUE_GET_TAG) || defined(QUICKJS_H)
#error "the evaluator can see the engine"
#endif

/// The library of regular expressions, which every unit is linked with, asks for these.
void *lre_realloc(void *opaque, void *ptr, size_t size) { return NULL; }
bool lre_check_stack_overflow(void *opaque, size_t size) { return false; }
int lre_check_timeout(void *opaque) { return 0; }
const uint64_t *lre_hash_key(void *opaque) { return NULL; }

static PTicket (*volatile evaluator)(PDesk *d) = ev_begin;

int main(void)
{
    printf("the evaluator needs nothing of the engine\n1 checks, %d failures\n", evaluator == NULL);
    return 0;
}
