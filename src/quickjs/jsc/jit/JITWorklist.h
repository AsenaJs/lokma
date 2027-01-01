/// Our own declarations for the port.
/// The inside of the worklist, for JITSafepoint.c and the tests. Everybody else: plan.h.
#ifndef LOKMA_JIT_WORKLIST_H
#define LOKMA_JIT_WORKLIST_H
#include "plan.h"
#include <stdio.h>

_Noreturn void JITPlan_crash(const char *file, int line, const char *what);
/// Stops the program in every build; only one for tests says where.
#ifdef NDEBUG
#define JIT_RELEASE_ASSERT(x) do { if (!(x)) __builtin_trap(); } while (0)
#else
#define JIT_RELEASE_ASSERT(x) do { if (!(x)) JITPlan_crash(__FILE_NAME__, __LINE__, #x); } while (0)
#endif

/// Waits for the end of a collection, and lets another thread take the place of this one meanwhile.
void JITWorklist_lockRightToRun(JITWorkerSlot *slot);
bool Safepoint_isKnownToBeLiveAfterGC(Safepoint *s);
void Safepoint_checkLivenessAndVisitChildren(Safepoint *s, SlotVisitor *v), Safepoint_cancel(Safepoint *s);
void JITPlan_notifyCompiling(JITPlan *p);
/// Of this thread, also in a child that it has made with fork().
const void *JITPlan_currentThread(void);
typedef struct JITPlanCompileTimes { double baseline, dfg, ftl, ftlDFG, ftlB3; } JITPlanCompileTimes;
/// Seconds of all plans of the process, counted with reportTotalCompileTimes.
JITPlanCompileTimes JITPlan_totalCompileTimes(void);
/// Heap::worldIsStopped, with the collector's patch: true from the moment when no compiler has the right to run until they get it back.
bool Heap_worldIsStopped(VM *vm);
void JITWorklist_dump(FILE *out);
#endif
