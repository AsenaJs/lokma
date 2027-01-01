/// The operations as a table: name, address, convention, and what each does. After assembler/JITOperationList.* of JavaScriptCore (two-clause BSD). For builds with assertions (LOKMA_JSC_ASSERTS) alone:
/// there every link asks whether a call out of machine code goes to an operation. The table names all operations, so a program with it links only when each has a body or a stand-in; the unit shell
/// has the same three weakly for itself.
#include "operations.h"
#if defined(LOKMA_JSC_ASSERTS)
#include <pthread.h>

#define COUNT_(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, count, ...) count
#define COUNT(...) COUNT_(__VA_ARGS__, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)
const JITOperationInfo jitOperations[numberOfJITOperations] = {
#define JIT_OPERATION(name, declaredThrowing, result, arguments) \
    [operationID##name] = { #name, (const void *)operation##name, declaredThrowing, ResultIs##result, sizeof(#arguments) == sizeof("(void)") && #arguments[1] == 'v' ? 0 : COUNT arguments },
#include "operations.def"
#undef JIT_OPERATION
};

const JITOperationEffects jitOperationEffects[numberOfJITOperations] = {
#define JIT_OPERATION_EFFECTS(name, frame, collects, script, exception, writes, evidence) \
    [operationID##name] = { OperationFrame_##frame, OperationCollects_##collects, OperationScript_##script, OperationException_##exception, OperationWrites_##writes, OperationEvidence_##evidence },
#include "operation_effects.def"
#undef JIT_OPERATION_EFFECTS
};
enum {
#define JIT_OPERATION_EFFECTS(name, ...) effectsOf##name,
#include "operation_effects.def"
#undef JIT_OPERATION_EFFECTS
    numberOfEffects
};
#define JIT_OPERATION_EFFECTS(name, ...) _Static_assert((int)effectsOf##name == (int)operationID##name, "operation_effects.def has the order of operations.def");
#include "operation_effects.def"
#undef JIT_OPERATION_EFFECTS
_Static_assert((int)numberOfEffects == (int)numberOfJITOperations, "effects for each operation");

/// Places for addresses, found by their hash: the number of the operation + 1, 0 for an empty one.
enum { numberOfPlaces = 2048 };
_Static_assert(numberOfJITOperations * 2 <= numberOfPlaces && numberOfJITOperations < UINT16_MAX, "half of the places stay empty");
static uint16_t places[numberOfPlaces];
static uint32_t firstPlaceOf(const void *address) { return (uint32_t)(((uintptr_t)address >> 4) * UINT32_C(0x9e3779b1) >> 7) % numberOfPlaces; }
static void fill(void)
{
    for (uint32_t i = 0; i < numberOfJITOperations; i++) {
        uint32_t at = firstPlaceOf(jitOperations[i].address);
        while (places[at])
            at = (at + 1) % numberOfPlaces;
        places[at] = (uint16_t)(i + 1);
    }
}

/// Any thread.
const JITOperationInfo *JITOperation_find(const void *address)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, fill);
    for (uint32_t at = firstPlaceOf(address); places[at]; at = (at + 1) % numberOfPlaces) {
        if (jitOperations[places[at] - 1].address == address)
            return &jitOperations[places[at] - 1];
    }
    return NULL;
}
#endif
