/// One pool of helper threads for the whole process, shared by whatever works beside the programs. After runtime/HelperThreadPool.h (two-clause BSD). Each class gets at least its minimum
/// of threads while it has work, also when the pool is full, so that none can starve another one into a deadlock; the rest goes by weight. For plans: plan.h. For markers beside the first: the marking beside the program.
///
/// The lock of the pool is a leaf: a client may call into the pool with locks of its own, and the pool calls no client under its lock.
#ifndef LOKMA_HELPER_THREAD_POOL_H
#define LOKMA_HELPER_THREAD_POOL_H
#include "plan.h"

typedef enum HelperThreadClass { HelperThreadClass_GC, HelperThreadClass_JIT, HelperThreadClass_Wasm, numberOfHelperThreadClasses } HelperThreadClass;
typedef enum TaskResult { TaskResult_Ran, TaskResult_NoWork } TaskResult;

/// Registered once, for the life of the process. All but `runOneTask` belongs to the pool.
typedef struct HelperThreadClient {
    /// On a thread of the pool, without its lock. Whoever says NoWork has told its demand anew before.
    TaskResult (*runOneTask)(struct HelperThreadClient *client);
    struct HelperThreadClient *next;
    HelperThreadClass helperClass;
    uint32_t maxConcurrency, demand, running, blocked;
    bool isUnregistering;
} HelperThreadClient;

/// How many threads this class may have at once; 0 if the host allows none.
uint32_t HelperThreadPool_maxConcurrency(HelperThreadClass helperClass);
void HelperThreadPool_registerClient(HelperThreadClient *client, HelperThreadClass helperClass, uint32_t maxConcurrency);
/// Waits until none of its tasks runs.
void HelperThreadPool_unregisterClient(HelperThreadClient *client), HelperThreadPool_waitUntilIdle(HelperThreadClient *client);
void HelperThreadPool_setDemand(HelperThreadClient *client, uint32_t demand);
/// BlockingScope: a task that waits for something long lets another thread take its place.
void HelperThreadPool_willBlock(HelperThreadClient *client), HelperThreadPool_didUnblock(HelperThreadClient *client);
/// False: no thread has come, because the system refuses one or the host has not lent one yet. Whoever has to wait for a task then does it alone.
bool HelperThreadPool_hasThread(void);

typedef struct HelperThreadStatistics {
    uint32_t capacity, maxThreads, liveThreads, peakLiveThreads, running, blocked;
    uint64_t blockingEvents;
    struct { uint32_t running, demand, peakRunning; uint64_t tasks, tasksWithNoWork, migrations; } classes[numberOfHelperThreadClasses];
} HelperThreadStatistics;
HelperThreadStatistics HelperThreadPool_statistics(void);

/// Prepare drains host submissions and holds the pool lock until the parent or child hook.
/// Register host queue fork handlers before the first plan so prepare runs before the host locks its queue.
/// A host request must enqueue asynchronously without taking client locks held by the caller or fork handlers.
/// In the child, the host must discard all inherited worker requests, including any enqueue in progress.
void HelperThreadPool_prepareFork(void), HelperThreadPool_parentAfterFork(void);
/// No worker, no demand.
void HelperThreadPool_childAfterFork(void);
#endif
