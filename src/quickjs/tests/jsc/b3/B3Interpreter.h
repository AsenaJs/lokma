#ifndef LOKMA_B3_INTERPRETER_H
#define LOKMA_B3_INTERPRETER_H
/// Runs a procedure of B3 as it stands, value by value, for tests only: the same procedure before and after a phase has to give the same trace. Whole numbers, floating point, memory,
/// variables, Phis, checks, calls and terminals; no vectors, no WebAssembly, no tuples.
/// Behind lowerMacros (`hasQuirks`) a narrow atomic and a narrow load that acquires give what the processor gives: upper bits that mean nothing, and on arm64 the sign.
///
/// - Memory is `size` bytes at the address B3InterpreterBase, and one byte is one number of a heap: an access whose bytes are not all in its range is a fault of the test or of a phase.
/// - Whatever may be seen from outside goes into the trace: a call that has to run (with its arguments and the memory that it reads), an exit (with the operands of the stackmap and
///   all memory), a trap, the end (with the result and all memory).
/// - A call or patchpoint is a function of its number (first child of a CCall, generatorData of a patchpoint), its arguments and what its effects let it read; it changes bytes in the
///   range that it writes, but none at `immutableFrom` or above.
#include "../../../jsc/b3/B3Phases.h"

#define B3InterpreterBase UINT64_C(0x10000)
typedef struct B3Run B3Run;
struct B3Run {
    uint8_t *memory;
    uint32_t size, immutableFrom;
    /// Registers of the arguments, by number.
    uint64_t arguments[64];
    uint64_t maxSteps;
    uint32_t entrypoint;
    /// Out.
    uint64_t trace, steps;
    uint32_t numEvents;
    /// NULL when it ended by itself; else what is wrong, and at which value.
    const char *error;
    const B3Value *at;
    uint64_t pinned;
    /// Prints each event when set.
    bool verbose;
    /// Out: some value was not a number. Which of two such numbers comes out of an addition is open, so machine code need not give the same bits.
    bool sawNaN;
    /// Out: of the Return that ended it, else B3_Void.
    B3Type resultType;
    uint64_t result;
    /// Is shown each value with its result, may be NULL.
    void (*see)(void *data, const B3Value *v, uint64_t bits);
    void *seeData;
    /// What the lowering of macros needs, each may be NULL. `known` runs a call or patchpoint that the test knows (`children` are the values of its operands) and gives true; `outside` gives the
    /// bytes of an address that is not in `memory`, for reading; `jump` gives the successor of a terminal patchpoint that jumps to `target`, or -1.
    bool (*known)(B3Run *run, const B3Value *v, const uint64_t *children, uint64_t *result);
    const uint8_t *(*outside)(const B3Procedure *p, uint64_t address, uint32_t width);
    int32_t (*jump)(const B3Value *v, uint64_t target);
    /// For the lowering of FTL: where the frame pointer and the only stack slot are (0: no slot, and the frame pointer is 0x7000), and what is told of an exit with the values of its operands.
    uint64_t framePointer, slotBase;
    void (*exit)(B3Run *run, const B3Value *v, const uint64_t *operands, uint32_t count);
    void *exitData;
    bool (*isExit)(const B3Value *patchpoint);
    /// The heaps are numbers of the tree of ftl.h and say nothing about bytes: ranges are not asked.
    bool heapsAreNames;
};
void B3Interpreter_run(B3Procedure *p, B3Run *run);
/// Both ended in the same way, with the same events in the same order.
static inline bool B3Run_isSame(const B3Run *a, const B3Run *b) { return !a->error && !b->error && a->resultType == b->resultType && a->result == b->result && a->trace == b->trace && a->numEvents == b->numEvents; }
#endif
