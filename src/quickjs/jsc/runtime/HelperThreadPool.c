/// The threads that work beside the programs. After runtime/HelperThreadPool.cpp and wtf/AutomaticThread.cpp (two-clause BSD). A thread begins when there is more work than threads that look for
/// some, and ends after ten seconds without. New here: a host that sets the limit or lends threads (D4), a system that refuses a thread, fork().
#include "HelperThreadPool.h"
#include "options.h"
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <unistd.h>

enum { minJITThreads = 4, maxJITThreadsWithSeveralVMs = 4, minCapacity = 4, maxJITCompilerThreads = 6 };
enum { gcWeight = 4, jitWeight = 2, wasmWeight = 2 };
static const double idleTimeout = 10;

typedef struct Worker {
    Condition wakeUp;
    struct Worker *nextRequest;
    /// `hasArrived` is false from the request to the host until its thread comes.
    bool hasUnderlyingThread, hasArrived, isWaiting, hasLastClass;
    HelperThreadClass lastClass;
    HelperThreadClient *client;
} Worker;
/// Fixed when the pool is made or the host changes.
typedef struct ClassLimits { _Atomic uint32_t max; uint32_t min, weight; } ClassLimits;
typedef struct ClassState { uint32_t running, peakRunning; HelperThreadClient *lastServed; uint64_t tasks, tasksWithNoWork, migrations; } ClassState;

static struct HelperThreadPool {
    Lock lock;
    Condition clientBecameIdle, threadEnded;
    Worker *workers;
    uint32_t forkWaiters, activeSubmissions, pausedSubmissions;
    bool wakeDeferred;
    HelperThreadClass nextMinimum;
    uint32_t workerCount, workerCapacity;
    HelperThreadClient *clients;
    ClassLimits limits[numberOfHelperThreadClasses];
    ClassState classes[numberOfHelperThreadClasses];
    uint32_t cores, capacity, running, blocked, peakLiveThreads;
    uint64_t blockingEvents;
    HelperThreadPoolHost host;
    bool hasHost, isChangingHost, threadWasRefused;
} pool;
static _Atomic uint32_t numberOfEnteredVMs;
static _Thread_local uint32_t enteredVMsOnThread, forkGeneration;
static _Thread_local uint32_t submissionDepth;
static _Thread_local const uint32_t *taskGeneration;

static inline void requirePoolInvariant(bool condition)
{
    if (!condition)
        __builtin_trap();
}
static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
static uint32_t most(uint32_t a, uint32_t b) { return a > b ? a : b; }
static uint32_t numberOfProcessorCores(void)
{
    const char *text = getenv("WTF_numberOfProcessorCores");
    if (text && atoi(text) > 0)
        return (uint32_t)atoi(text);
    long cores = sysconf(_SC_NPROCESSORS_ONLN);
    return cores < 1 ? 1 : (uint32_t)cores;
}

static void configure(HelperThreadClass helperClass, uint32_t max, uint32_t min, uint32_t weight)
{
    ClassLimits *limits = &pool.limits[helperClass];
    if (pool.hasHost)
        max = least(max, pool.host.maxConcurrency);
    limits->min = least(most(min, least(1, max)), max);
    limits->weight = weight;
    atomic_store_explicit(&limits->max, max, memory_order_relaxed);
}
/// With the lock, and without a thread.
static void configurePool(void)
{
    uint32_t cores = pool.cores = numberOfProcessorCores();
    configure(HelperThreadClass_GC, Options.numberOfGCMarkers ? Options.numberOfGCMarkers - 1 : 0, 1, gcWeight);
    configure(HelperThreadClass_JIT, least(maxJITCompilerThreads, cores), minJITThreads, jitWeight);
    configure(HelperThreadClass_Wasm, 0, 1, wasmWeight);
    pool.capacity = most(cores, 2) - 1;
    uint32_t count = pool.capacity + atomic_load_explicit(&pool.limits[HelperThreadClass_JIT].max, memory_order_relaxed);
    for (uint32_t i = 0; i < numberOfHelperThreadClasses; i++)
        count += pool.limits[i].min;
    if (pool.hasHost) {
        pool.capacity = least(pool.capacity, pool.host.maxConcurrency);
        count = least(count, pool.host.maxConcurrency);
    }
    if (count > pool.workerCapacity) {
        free(pool.workers);
        pool.workers = calloc(count, sizeof *pool.workers);
        if (!pool.workers)
            crashBecauseMemoryIsExhausted("the helper threads");
        pool.workerCapacity = count;
    }
    pool.workerCount = count;
}
static void createPool(void)
{
    Lock_lock(&pool.lock);
    configurePool();
    Lock_unlock(&pool.lock);
}
static void ensurePool(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, createPool);
}
uint32_t HelperThreadPool_maxConcurrency(HelperThreadClass helperClass)
{
    ensurePool();
    return atomic_load_explicit(&pool.limits[helperClass].max, memory_order_relaxed);
}

static uint32_t capacityFor(uint32_t enteredVMs)
{
    uint32_t others = most(enteredVMs, 1) - 1;
    return most(pool.capacity - least(others, pool.capacity), least(minCapacity, pool.capacity));
}
static uint32_t currentCapacity(void) { return capacityFor(atomic_load_explicit(&numberOfEnteredVMs, memory_order_relaxed)); }
static uint32_t currentMax(HelperThreadClass helperClass)
{
    uint32_t max = atomic_load_explicit(&pool.limits[helperClass].max, memory_order_relaxed);
    if (helperClass == HelperThreadClass_JIT && atomic_load_explicit(&numberOfEnteredVMs, memory_order_relaxed) > 1)
        return least(max, maxJITThreadsWithSeveralVMs);
    return max;
}

static uint32_t runnableTasks(HelperThreadClass helperClass)
{
    uint32_t shortfall = 0, max = currentMax(helperClass), running = pool.classes[helperClass].running;
    uint32_t available = max > running ? max - running : 0;
    for (HelperThreadClient *c = pool.clients; c && shortfall < available; c = c->next) {
        if (c->helperClass != helperClass || c->blocked)
            continue;
        uint32_t wanted = least(c->demand, c->maxConcurrency);
        if (wanted > c->running)
            shortfall += least(wanted - c->running, available - shortfall);
    }
    return shortfall;
}
/// A client with a blocked task gets no other thread: a compile that waits for the end of a collection would only be joined by more that wait.
static bool isEligible(const HelperThreadClient *c, HelperThreadClass helperClass)
{
    return c->helperClass == helperClass && c->demand > c->running && c->running < c->maxConcurrency && !c->blocked;
}
/// Around the clients, beginning behind the one that was served last.
static HelperThreadClient *eligibleClient(HelperThreadClass helperClass)
{
    ClassState *state = &pool.classes[helperClass];
    if (state->running >= currentMax(helperClass) || !pool.clients)
        return NULL;
    HelperThreadClient *first = state->lastServed && state->lastServed->next ? state->lastServed->next : pool.clients, *c = first;
    do {
        if (isEligible(c, helperClass))
            return state->lastServed = c;
        c = c->next ? c->next : pool.clients;
    } while (c != first);
    return NULL;
}
static HelperThreadClient *selectClient(void)
{
    for (uint32_t n = 0; n < numberOfHelperThreadClasses; n++) {
        HelperThreadClass i = (HelperThreadClass)((pool.nextMinimum + n) % numberOfHelperThreadClasses);
        HelperThreadClient *client = pool.classes[i].running < pool.limits[i].min ? eligibleClient(i) : NULL;
        if (client) {
            pool.nextMinimum = (HelperThreadClass)((i + 1) % numberOfHelperThreadClasses);
            return client;
        }
    }
    if (pool.running - pool.blocked >= currentCapacity())
        return NULL;
    HelperThreadClass best = numberOfHelperThreadClasses;
    for (HelperThreadClass i = 0; i < numberOfHelperThreadClasses; i++) {
        if (runnableTasks(i) && (best == numberOfHelperThreadClasses || pool.classes[i].running * pool.limits[best].weight < pool.classes[best].running * pool.limits[i].weight))
            best = i;
    }
    return best == numberOfHelperThreadClasses ? NULL : eligibleClient(best);
}

static uint32_t liveThreads(void)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < pool.workerCount; i++)
        count += pool.workers[i].hasUnderlyingThread;
    return count;
}

static bool poll(Worker *worker)
{
    HelperThreadClient *client = pool.isChangingHost ? NULL : selectClient();
    if (!client)
        return false;
    ClassState *state = &pool.classes[client->helperClass];
    client->running++;
    state->running++;
    state->peakRunning = most(state->peakRunning, state->running);
    state->tasks++;
    state->migrations += worker->hasLastClass && worker->lastClass != client->helperClass;
    worker->lastClass = client->helperClass;
    worker->hasLastClass = true;
    pool.running++;
    worker->client = client;
    return true;
}
/// setCurrentHelperThreadQOS(compilerThreadQOS()): on Linux with few cores a compiler gives way to the programs.
static void setPriority(HelperThreadClass helperClass)
{
#if defined(__APPLE__)
    (void)helperClass;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#elif defined(__linux__)
    if (pool.cores > 4)
        return;
    struct sched_param parameters = { 0 };
    sched_setscheduler(0, helperClass == HelperThreadClass_GC ? SCHED_OTHER : SCHED_BATCH, &parameters);
#else
    (void)helperClass;
#endif
}
static void wakeWorkers(void);
static void work(Worker *worker, uint32_t generation)
{
    HelperThreadClient *client = worker->client;
    const uint32_t *previousGeneration = taskGeneration;
    taskGeneration = &generation;
    TaskResult result = client->runOneTask(client);
    taskGeneration = previousGeneration;
    Lock_lock(&pool.lock);
    if (generation != forkGeneration)
        return;
    ClassState *state = &pool.classes[client->helperClass];
    requirePoolInvariant(client->running && state->running && pool.running);
    client->running--;
    state->running--;
    pool.running--;
    state->tasksWithNoWork += result == TaskResult_NoWork;
    if (!client->running)
        Condition_notifyAll(&pool.clientBecameIdle);
    worker->client = NULL;
    wakeWorkers();
}
/// A thread of our own waits for more work, one of the host goes back.
static bool waitForWork(Worker *worker)
{
    if (pool.isChangingHost || (pool.hasHost && pool.host.requestThread))
        return false;
    worker->isWaiting = true;
    Condition_waitFor(&worker->wakeUp, &pool.lock, idleTimeout);
    if (!worker->isWaiting)
        return true;
    worker->isWaiting = false;
    return false;
}
static void runWorker(void *data)
{
    Worker *worker = data;
    HelperThreadClass priority = numberOfHelperThreadClasses;
    Lock_lock(&pool.lock);
    worker->hasArrived = true;
    for (;;) {
        if (!poll(worker)) {
            if (waitForWork(worker))
                continue;
            break;
        }
        Lock_unlock(&pool.lock);
        if (!pool.host.requestThread && priority != worker->lastClass)
            setPriority(priority = worker->lastClass);
        uint32_t generation = forkGeneration;
        work(worker, generation);
        if (generation != forkGeneration) {
            Lock_unlock(&pool.lock);
            return;
        }
    }
    worker->hasUnderlyingThread = worker->hasArrived = worker->hasLastClass = false;
    Condition_notifyAll(&pool.threadEnded);
    Lock_unlock(&pool.lock);
}
static void *threadEntry(void *worker)
{
#if defined(__APPLE__)
    pthread_setname_np("HelperThread");
#elif defined(__linux__)
    pthread_setname_np(pthread_self(), "HelperThread");
#endif
    runWorker(worker);
    return NULL;
}
static bool startThread(Worker *worker)
{
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes))
        return false;
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LOKMA_HELPER_POOL_ASAN 1
#endif
#endif
#if defined(__APPLE__) && (!defined(NDEBUG) || defined(LOKMA_HELPER_POOL_ASAN) || defined(__SANITIZE_ADDRESS__))
    pthread_attr_setstacksize(&attributes, 1 << 20);
#elif defined(NDEBUG)
    pthread_attr_setstacksize(&attributes, 512 << 10);
#elif defined(__linux__) && !defined(__GLIBC__) && !defined(__BIONIC__)
    pthread_attr_setstacksize(&attributes, 1 << 20);
#endif
    pthread_t thread;
    worker->hasUnderlyingThread = worker->hasArrived = true;
    int error = pthread_create(&thread, &attributes, threadEntry, worker);
    pthread_attr_destroy(&attributes);
    if (error)
        worker->hasUnderlyingThread = worker->hasArrived = false;
    return !error;
}

/// AutomaticThreadCondition::notifyOne: a thread that sleeps, or else a new one.
static void notifyOne(Worker **requests)
{
    for (uint32_t i = 0; i < pool.workerCount; i++) {
        Worker *worker = &pool.workers[i];
        if (worker->hasUnderlyingThread && worker->isWaiting) {
            worker->isWaiting = false;
            Condition_notifyOne(&worker->wakeUp);
            return;
        }
    }
    for (uint32_t i = 0; i < pool.workerCount; i++) {
        Worker *worker = &pool.workers[i];
        if (worker->hasUnderlyingThread)
            continue;
        if (pool.hasHost && pool.host.requestThread) {
            worker->hasUnderlyingThread = true;
            worker->nextRequest = *requests;
            *requests = worker;
        } else if (!startThread(worker))
            pool.threadWasRefused = true;
        return;
    }
}
static Worker *reserveWorkers(void)
{
    uint32_t guaranteed = 0, others = 0;
    for (HelperThreadClass i = 0; i < numberOfHelperThreadClasses; i++) {
        uint32_t running = pool.classes[i].running, min = pool.limits[i].min, runnable = runnableTasks(i);
        uint32_t fromMin = least(runnable, min > running ? min - running : 0);
        guaranteed += fromMin;
        others += runnable - fromMin;
    }
    uint32_t busy = pool.running - pool.blocked, capacity = currentCapacity();
    uint32_t wanted = guaranteed + least(others, capacity > busy + guaranteed ? capacity - busy - guaranteed : 0);
    uint32_t awaiting = 0;
    for (uint32_t i = 0; i < pool.workerCount; i++)
        awaiting += pool.workers[i].hasUnderlyingThread && !pool.workers[i].isWaiting && !pool.workers[i].client;
    if (awaiting >= wanted)
        return NULL;
    Worker *requests = NULL;
    pool.threadWasRefused = false;
    for (; awaiting < wanted && !pool.threadWasRefused; awaiting++)
        notifyOne(&requests);
    pool.peakLiveThreads = most(pool.peakLiveThreads, liveThreads());
    return requests;
}
static void wakeWorkers(void)
{
    do {
        if (pool.isChangingHost)
            return;
        if (pool.forkWaiters) {
            pool.wakeDeferred = true;
            return;
        }
        pool.wakeDeferred = false;
        Worker *requests = reserveWorkers();
        if (!requests)
            return;
        HelperThreadPoolHost host = pool.host;
        uint32_t generation = forkGeneration;
        pool.activeSubmissions++;
        submissionDepth++;
        Lock_unlock(&pool.lock);
        while (requests) {
            Worker *worker = requests;
            requests = worker->nextRequest;
            host.requestThread(host.context, runWorker, worker);
            if (generation != forkGeneration) {
                Lock_lock(&pool.lock);
                return;
            }
        }
        Lock_lock(&pool.lock);
        pool.activeSubmissions--;
        submissionDepth--;
        if (pool.isChangingHost || pool.forkWaiters)
            Condition_notifyAll(&pool.threadEnded);
    } while (pool.wakeDeferred);
}

void HelperThreadPool_registerClient(HelperThreadClient *client, HelperThreadClass helperClass, uint32_t maxConcurrency)
{
    ensurePool();
    Lock_lock(&pool.lock);
    client->helperClass = helperClass;
    client->maxConcurrency = maxConcurrency;
    client->demand = client->running = client->blocked = 0;
    client->isUnregistering = false;
    client->next = pool.clients;
    pool.clients = client;
    Lock_unlock(&pool.lock);
}
void HelperThreadPool_unregisterClient(HelperThreadClient *client)
{
    Lock_lock(&pool.lock);
    client->isUnregistering = true;
    client->demand = 0;
    while (client->running)
        Condition_wait(&pool.clientBecameIdle, &pool.lock);
    for (uint32_t i = 0; i < numberOfHelperThreadClasses; i++) {
        if (pool.classes[i].lastServed == client)
            pool.classes[i].lastServed = NULL;
    }
    HelperThreadClient **link = &pool.clients;
    while (*link != client)
        link = &(*link)->next;
    *link = client->next;
    Lock_unlock(&pool.lock);
}
void HelperThreadPool_setDemand(HelperThreadClient *client, uint32_t demand)
{
    Lock_lock(&pool.lock);
    if (!client->isUnregistering) {
        uint32_t before = client->demand;
        client->demand = demand;
        if (before < demand || (demand && pool.threadWasRefused))
            wakeWorkers();
    }
    Lock_unlock(&pool.lock);
}
void HelperThreadPool_waitUntilIdle(HelperThreadClient *client)
{
    Lock_lock(&pool.lock);
    while (client->running)
        Condition_wait(&pool.clientBecameIdle, &pool.lock);
    Lock_unlock(&pool.lock);
}
bool HelperThreadPool_hasThread(void)
{
    bool found = false;
    Lock_lock(&pool.lock);
    for (uint32_t i = 0; i < pool.workerCount && !found; i++)
        found = pool.workers[i].hasArrived;
    Lock_unlock(&pool.lock);
    return found;
}

void HelperThreadPool_willBlock(HelperThreadClient *client)
{
    if (taskGeneration && *taskGeneration != forkGeneration)
        return;
    Lock_lock(&pool.lock);
    requirePoolInvariant(client->running > client->blocked);
    pool.blocked++;
    client->blocked++;
    pool.blockingEvents++;
    wakeWorkers();
    Lock_unlock(&pool.lock);
}
void HelperThreadPool_didUnblock(HelperThreadClient *client)
{
    if (taskGeneration && *taskGeneration != forkGeneration)
        return;
    Lock_lock(&pool.lock);
    requirePoolInvariant(pool.blocked && client->blocked);
    pool.blocked--;
    client->blocked--;
    wakeWorkers();
    Lock_unlock(&pool.lock);
}

void HelperThreadPool_didEnterVM(void)
{
    enteredVMsOnThread++;
    atomic_fetch_add_explicit(&numberOfEnteredVMs, 1, memory_order_relaxed);
}
void HelperThreadPool_didExitVM(void)
{
    enteredVMsOnThread--;
    uint32_t before = atomic_fetch_sub_explicit(&numberOfEnteredVMs, 1, memory_order_relaxed);
    if (before <= 1)
        return;
    ensurePool();
    Lock_lock(&pool.lock);
    if (before == 2 || capacityFor(before - 1) != capacityFor(before))
        wakeWorkers();
    Lock_unlock(&pool.lock);
}

/// Threads of the old host end first. Nobody may give the pool work meanwhile.
void HelperThreadPool_setHost(const HelperThreadPoolHost *host)
{
    ensurePool();
    Lock_lock(&pool.lock);
    for (HelperThreadClient *c = pool.clients; c; c = c->next)
        requirePoolInvariant(!c->demand);
    pool.isChangingHost = true;
    for (uint32_t i = 0; i < pool.workerCount; i++) {
        pool.workers[i].isWaiting = false;
        Condition_notifyAll(&pool.workers[i].wakeUp);
    }
    while (pool.activeSubmissions || liveThreads())
        Condition_wait(&pool.threadEnded, &pool.lock);
    pool.isChangingHost = false;
    pool.hasHost = host;
    pool.host = host ? *host : (HelperThreadPoolHost){ 0 };
    configurePool();
    Lock_unlock(&pool.lock);
}

HelperThreadStatistics HelperThreadPool_statistics(void)
{
    ensurePool();
    Lock_lock(&pool.lock);
    HelperThreadStatistics result = { .capacity = pool.capacity, .maxThreads = pool.workerCount, .liveThreads = liveThreads(), .running = pool.running, .blocked = pool.blocked, .blockingEvents = pool.blockingEvents };
    result.peakLiveThreads = most(pool.peakLiveThreads, result.liveThreads);
    for (uint32_t i = 0; i < numberOfHelperThreadClasses; i++) {
        const ClassState *state = &pool.classes[i];
        result.classes[i].running = state->running;
        result.classes[i].peakRunning = state->peakRunning;
        result.classes[i].tasks = state->tasks;
        result.classes[i].tasksWithNoWork = state->tasksWithNoWork;
        result.classes[i].migrations = state->migrations;
    }
    for (HelperThreadClient *c = pool.clients; c; c = c->next)
        result.classes[c->helperClass].demand += c->demand;
    Lock_unlock(&pool.lock);
    return result;
}

void HelperThreadPool_prepareFork(void)
{
    ensurePool();
    Lock_lock(&pool.lock);
    pool.forkWaiters++;
    pool.pausedSubmissions += submissionDepth;
    while (pool.activeSubmissions > pool.pausedSubmissions)
        Condition_wait(&pool.threadEnded, &pool.lock);
}
void HelperThreadPool_parentAfterFork(void)
{
    pool.pausedSubmissions -= submissionDepth;
    if (!--pool.forkWaiters && pool.wakeDeferred)
        wakeWorkers();
    Lock_unlock(&pool.lock);
}
void HelperThreadPool_childAfterFork(void)
{
    for (uint32_t i = 0; i < pool.workerCount; i++)
        pool.workers[i] = (Worker){ 0 };
    for (HelperThreadClient *c = pool.clients; c; c = c->next) {
        c->demand = c->running = c->blocked = 0;
        c->isUnregistering = false;
    }
    for (uint32_t i = 0; i < numberOfHelperThreadClasses; i++)
        pool.classes[i].running = 0;
    pool.running = pool.blocked = 0;
    pool.threadWasRefused = pool.isChangingHost = false;
    pool.forkWaiters = 0;
    pool.activeSubmissions = pool.pausedSubmissions = submissionDepth = 0;
    pool.wakeDeferred = false;
    forkGeneration++;
    atomic_store_explicit(&numberOfEnteredVMs, enteredVMsOnThread, memory_order_relaxed);
    Lock_unlock(&pool.lock);
}
