/// Border 5.4 of lokma-jit: how a part is tested alone, and how the joined whole is forced into its rare states. From the behaviour of b3/testb3.h, b3/air/testair.cpp, assembler/testmasm.cpp,
/// dfg/testdfg.cpp, dfg/DFGOSRExitFuzz.h, runtime/ExceptionFuzz.cpp, jit/ExecutableAllocationFuzz.cpp, runtime/*FuzzerAgent.cpp, tools/JSDollarVM.cpp (BSD), no line is copied.
/// Nothing of it is in a release: all of it stands behind LOKMA_JIT_TESTS.
#ifndef LOKMA_TESTING_H
#define LOKMA_TESTING_H
#include "thunks.h"
#include "yarr.h"

/// A unit of C tests: `testb3 [filter] [-O0|-O1|-O2]`. RUN takes one test, the others go through all pairs of a list of operands. Each test compiles, runs, compares with what C gives.
/// They are independent, so the shell runs them on as many threads as `LIMIT` allows, each with a VM of its own. Exit code 1 and the name of the test at the first failure of each.
typedef struct TestCase { const char *name; void (*run)(void *a, void *b); void *a, *b; } TestCase;
void Test_add(const char *name, void (*run)(void *a, void *b), void *a, void *b);
int Test_main(int argc, char **argv, void (*addAll)(void));
_Noreturn void Test_fail(const char *file, int line, const char *what);
#define CHECK(x) ((x) ? (void)0 : Test_fail(__FILE__, __LINE__, #x))
/// The -O of the command line, 2 without one.
int Test_optLevel(void);
/// The lists of b3/testb3.h with their lengths: the short ones for tests that try all pairs, the long ones (...More) for tests of one operand.
extern const int8_t int8Operands[9];
extern const int16_t int16Operands[9];
extern const int32_t int32Operands[9], int32OperandsMore[25];
extern const int64_t int64Operands[13], int64OperandsMore[29];
/// 23 for each width; smallest, largest and epsilon are those of the width.
extern const double doubleOperands[23];
extern const float floatOperands[23];
/// The code of the test under a disassembler (llvm-mc of the pinned compiler, in a process of its own): for tests that ask for an instruction or its absence.
bool Test_usesInstruction(const ExecutableMemoryHandle *code, const char *mnemonic);

/// A world for a part that has no neighbours yet. An operation without a body stops the process and says its name; a test puts one of its own in its place.
VM *Test_newVM(void);
/// NULL puts the stand-in back. It stops the process for an operation that has a body already, and in a test that runs beside others: the bodies are of the whole process.
void Test_setOperation(JITOperationID id, const void *body);

/// Fuzzing by count. Each point counts up; at `fireAt` it acts once, from `fireAtOrAfter` on always; `seed` acts by chance with a written probability. At its end a program prints the counts, so a
/// driver runs it once to count and then once for each number, or for a sample of them.
typedef enum FuzzPoint {
    /// Behind each operation that can throw: an exception that no script has thrown.
    Fuzz_Exception,
    /// Each speculation of DFG and FTL exits although nothing was wrong. Counted while it runs.
    Fuzz_OSRExit,
    /// The same, counted while it is compiled (fireOSRExitFuzzAtStatic): only the speculation with this number asks at all. One place, however often it runs.
    Fuzz_OSRExitStatic,
    /// LinkBuffer gets no memory.
    Fuzz_ExecutableAllocation,
    /// The heap gives none (RangeError). JavaScriptCore stops the process there, we do not.
    Fuzz_HeapAllocation,
    /// A collection at each slow path of an allocation, and at each safepoint.
    Fuzz_Collection,
    /// A trap at each check.
    Fuzz_Trap,
    /// A finished plan is put in at a random later moment.
    Fuzz_PlanReady,
    numberOfFuzzPoints
} FuzzPoint;
typedef struct FuzzState { uint32_t fireAt, fireAtOrAfter; double probability; uint64_t seed; _Atomic uint32_t count; } FuzzState;
extern FuzzState fuzzStates[numberOfFuzzPoints];
bool Fuzz_fires(FuzzPoint point);
/// "Exception:at=3;OSRExit:from=5;Trap:p=0.01;seed=7": also read from LOKMA_FUZZ and from --fuzz=. A name that is not a point stops the process.
void Fuzz_configure(const char *specification);

/// Evidence. "It passed" means nothing if the state that was to be tried never came. Each point that the table of a gate asks for writes a row the first time it is passed, and counts after that; a
/// program in the unit shell prints all of them at its end as lines of JSON. `tools/coverage.ts` joins them with the list of what must be there. A cell without a row is not proved: neither a tier that
/// is switched off, nor a compile that failed, nor a stand-in, nor a bailout counts as a pass.
typedef enum EvidenceKind {
    /// `what` is the DFGNodeType, `tier` who wrote code for it.
    Evidence_NodeLowered,
    /// `what` is the ExitKind; `detail` says whether it went on in the interpreter (0) or in Baseline (1).
    Evidence_ExitTaken,
    /// `what` is the CommonJITThunkID of the handler.
    Evidence_InlineCacheHit,
    /// `what` is the JITOperationID; `detail` is 1 if an exception came back.
    Evidence_OperationCalled,
    Evidence_FunctionEntered, Evidence_LoopEntered, Evidence_CompileFinished, Evidence_CompileFailed,
    /// `what` is the YarrJITFailureReason, 0 for machine code; `detail` the number of the entry.
    Evidence_RegExpCompiled,
    /// `what` is the bit; `detail` 0 machine code, 1 the interpreter of Yarr, 2 an operation, 3 a check in a loop.
    Evidence_TrapServed,
    /// A stand-in of the unit shell answered: the run proves nothing about that part.
    Evidence_StandIn,
    numberOfEvidenceKinds
} EvidenceKind;
typedef struct EvidenceRow { uint8_t kind, tier, detail; uint32_t what, bytecodeIndex; const CodeBlock *code; uint64_t hits; } EvidenceRow;
void Evidence_note(VM *vm, EvidenceKind kind, uint32_t what, uint8_t tier, uint8_t detail, const CodeBlock *code, uint32_t bytecodeIndex);
/// First line of each output: processor, build, library, seed, and every option with the value that it has at the end, after what one option has done to another. An unknown name of an option stops the
/// process. With `forceEagerCompilation` for example `useConcurrentJIT` is off, whatever the command line said.
void Evidence_printManifest(VM *vm);
/// All rows and the counts of fuzzStates, as lines of JSON, to the file of LOKMA_EVIDENCE or to the standard output. Once; Test_main and the end of the process call it.
void Evidence_flush(void);
/// Hits of all rows of this kind and `what`, for a unit that asks whether its path ran.
uint64_t Evidence_hits(EvidenceKind kind, uint32_t what);
/// The library in JavaScript that the manifest names ("none" without this call).
void Test_setLibrary(const char *name);

/// FuzzerAgent: stands between a profile and DFG's parser and may answer another kind than was seen. A wrong prediction may cost time, never an answer.
typedef enum FuzzerAgentKind { Agent_None, Agent_Randomizing, Agent_DoublePrediction, Agent_WideningNumberPrediction, Agent_NarrowingNumberPrediction, Agent_FromFile, Agent_WritesFile } FuzzerAgentKind;
uint64_t FuzzerAgent_getPrediction(VM *vm, CodeBlock *code, uint32_t bytecodeIndex, uint64_t original);
/// Also --agent=Randomizing|DoublePrediction|WideningNumberPrediction|NarrowingNumberPrediction|FromFile:<path>|WritesFile:<path>. The seed is that of --fuzz=.
void FuzzerAgent_select(FuzzerAgentKind kind, const char *path);
/// The two agents of files name a place with this text, which has to be the same in the next run; without it they are stand-ins. Lines of the file: text:hexadecimal.
typedef void FuzzerAgentKeyFunction(const CodeBlock *code, uint32_t bytecodeIndex, char *to, size_t size);
void FuzzerAgent_setKeyFunction(FuzzerAgentKeyFunction *function);

/// $vm: the object that a test script finds as `$vm` in the unit shell. Each of its functions is a row X(name, what it answers).
#define DOLLAR_VM(X) \
    X(dfgTrue, "true in code of DFG and FTL") X(ftlTrue, "true in code of FTL") X(isFinalTier, "no better code will come") X(OSRExit, "exits here") \
    X(jitType, "the tier of a function: none, interpreter, baseline, dfg, ftl") X(numberOfDFGCompiles, "how often a function was compiled by DFG") X(reoptimizationRetryCount, "how often it was thrown away") \
    X(noDFG, "never for this function") X(noFTL, "never for this function") X(noInline, "never into a caller") X(optimizeNextInvocation, "its counter runs out at the next call") \
    X(ensureCompiled, "waits for all plans of a function") X(gc, "a full collection") X(edenGC, "a small one") X(deleteAllCompiledCode, "from the next job on") X(codeBlockFor, "its counters and sizes, as text") \
    X(structureID, "of an object") X(indexingMode, "of a list") X(isRope, "of a text") X(watchpointState, "of a set of the realm by name") X(haveABadTime, "puts the realm there") \
    X(fuzzCounts, "all of fuzzStates") X(regExpJITState, "which of the four codes an expression has, and why not")

/// Puts `$vm` on the global object. A function that no part has given says its name and stops; gc, fuzzCounts, dfgTrue and ftlTrue work from the start. `function` is the JSCFunction of the engine
/// that the unit is built with; a name that is not in DOLLAR_VM stops the process.
void Test_installDollarVM(JSGlobalObject *ctx);
void Test_setDollarVM(const char *name, const void *function);

/// How long each step took, for the numbers of section "As efficient": compile time by phase, bytes of code by LinkBufferProfile, exits by kind and place.
typedef struct JITStatistics { uint64_t nanoseconds[4], functions[4], bytecodes[4], codeBytes[numberOfProfiles], exitsCompiled[2], exitsTaken[2]; } JITStatistics;
extern JITStatistics jitStatistics;
#endif
