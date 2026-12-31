/// After wtf/Lock.h, LockAlgorithmInlines.h, Condition.h and the part of ParkingLot.cpp that they stand on (two-clause BSD). Who sleeps waits in one of a fixed number of queues, chosen by the
/// address; the queue keeps the order of arrival, and about once a millisecond an unlock hands the lock to the first instead of letting all race for it. POSIX only.
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "wtf.h"

enum { isHeldBit = 1, hasParkedBit = 2, buckets = 64 };
enum { BargingOpportunity, DirectHandoff };

#if defined(__APPLE__) && defined(__aarch64__)
enum { pauseSteps = 9, yieldSteps = 5 };
#elif defined(__APPLE__)
enum { pauseSteps = 0, yieldSteps = 40 };
#elif defined(__x86_64__)
enum { pauseSteps = 6, yieldSteps = 0 };
#else
enum { pauseSteps = 8, yieldSteps = 0 };
#endif

typedef struct Parked {
    struct Parked *next;
    const void *address;
    pthread_cond_t woken;
    intptr_t token;
    bool unparked;
} Parked;

typedef struct Bucket {
    pthread_mutex_t mutex;
    Parked *head, *tail;
    double nextFairTime;
    uint64_t random;
} Bucket;

static Bucket table[buckets];
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void makeBuckets(void)
{
    for (uint32_t i = 0; i < buckets; i++) {
        if (pthread_mutex_init(&table[i].mutex, NULL))
            crashBecauseMemoryIsExhausted("the queue of a lock");
        table[i].random = i * 0x9e3779b97f4a7c15u + 1;
    }
}

static void lockBucketsForFork(void)
{
    pthread_once(&once, makeBuckets);
    for (uint32_t i = 0; i < buckets; i++)
        pthread_mutex_lock(&table[i].mutex);
}
static void unlockBucketsInParent(void)
{
    for (uint32_t i = buckets; i--;)
        pthread_mutex_unlock(&table[i].mutex);
}
/// A child of fork() has the queues and not the threads in them, and one of those may have held a queue. First of all handlers, so that the next one can already unlock.
static void forgetWaiters(void)
{
    for (uint32_t i = buckets; i--;) {
        table[i].head = table[i].tail = NULL;
        pthread_mutex_unlock(&table[i].mutex);
    }
}
__attribute__((constructor)) static void registerFork(void)
{
    pthread_once(&once, makeBuckets);
    if (pthread_atfork(lockBucketsForFork, unlockBucketsInParent, forgetWaiters))
        crashBecauseMemoryIsExhausted("pthread_atfork");
}

static Bucket *bucketFor(const void *address)
{
    pthread_once(&once, makeBuckets);
    return &table[((uintptr_t)address * 0x9e3779b97f4a7c15u) >> 58];
}

static void clockNow(struct timespec *t) { clock_gettime(CLOCK_MONOTONIC, t); }

static double seconds(void)
{
    struct timespec t;
    clockNow(&t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static void makeWoken(pthread_cond_t *woken)
{
#ifdef __APPLE__
    int failed = pthread_cond_init(woken, NULL);
#else
    pthread_condattr_t attributes;
    if (pthread_condattr_init(&attributes))
        crashBecauseMemoryIsExhausted("the queue of a lock");
    int failed = pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC) || pthread_cond_init(woken, &attributes);
    pthread_condattr_destroy(&attributes);
#endif
    if (failed)
        crashBecauseMemoryIsExhausted("the queue of a lock");
}

static int sleepUntil(Parked *parked, pthread_mutex_t *mutex, double deadline)
{
    if (deadline < 0)
        return pthread_cond_wait(&parked->woken, mutex);
    double at = deadline;
    if (at > 1e9) {
        double limit = seconds() + 1e9;
        if (at > limit)
            at = limit;
    }
#ifdef __APPLE__
    at -= seconds();
    if (at <= 0)
        return ETIMEDOUT;
#endif
    struct timespec t = { .tv_sec = (time_t)at };
    t.tv_nsec = (long)((at - (double)t.tv_sec) * 1e9);
#ifdef __APPLE__
    return pthread_cond_timedwait_relative_np(&parked->woken, mutex, &t);
#else
    return pthread_cond_timedwait(&parked->woken, mutex, &t);
#endif
}

static void take(Bucket *bucket, Parked *parked)
{
    Parked *before = NULL;
    for (Parked *p = bucket->head; p != parked; p = p->next)
        before = p;
    if (before)
        before->next = parked->next;
    else
        bucket->head = parked->next;
    if (bucket->tail == parked)
        bucket->tail = before;
}

typedef struct ConditionWait {
    Bucket *bucket;
    Parked *parked;
    Condition *condition;
} ConditionWait;

static void cancelWait(void *data)
{
    ConditionWait *wait = data;
    Parked *parked = wait->parked;
    if (!parked->unparked)
        take(wait->bucket, parked);
    pthread_mutex_unlock(&wait->bucket->mutex);
    pthread_cond_destroy(&parked->woken);
    if (parked->unparked)
        Condition_notifyOne(wait->condition);
}

typedef bool Validate(const void *data);
typedef void BeforeSleep(void *data);

static bool park(const void *address, Validate *validate, const void *validateData, BeforeSleep *beforeSleep, void *sleepData, double deadline, intptr_t *token)
{
    Bucket *bucket = bucketFor(address);
    Parked parked = { .address = address };
    pthread_mutex_lock(&bucket->mutex);
    if (!validate(validateData)) {
        pthread_mutex_unlock(&bucket->mutex);
        return false;
    }
    makeWoken(&parked.woken);
    if (bucket->tail)
        bucket->tail->next = &parked;
    else
        bucket->head = &parked;
    bucket->tail = &parked;
    int oldCancelState = PTHREAD_CANCEL_DISABLE;
    if (beforeSleep) {
        pthread_mutex_unlock(&bucket->mutex);
        beforeSleep(sleepData);
        pthread_mutex_lock(&bucket->mutex);
        ConditionWait wait = { bucket, &parked, (Condition *)validateData };
        pthread_cleanup_push(cancelWait, &wait);
        while (!parked.unparked) {
            if (sleepUntil(&parked, &bucket->mutex, deadline) == ETIMEDOUT && !parked.unparked && seconds() >= deadline) {
                take(bucket, &parked);
                break;
            }
        }
        pthread_cleanup_pop(0);
    } else {
        pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &oldCancelState);
        while (!parked.unparked)
            pthread_cond_wait(&parked.woken, &bucket->mutex);
    }
    pthread_mutex_unlock(&bucket->mutex);
    pthread_cond_destroy(&parked.woken);
    if (!beforeSleep)
        pthread_setcancelstate(oldCancelState, NULL);
    if (token)
        *token = parked.token;
    return parked.unparked;
}

typedef struct UnparkResult { bool didUnparkThread, mayHaveMoreThreads, timeToBeFair; } UnparkResult;

static void unparkOne(const void *address, intptr_t (*callback)(UnparkResult, void *), void *data)
{
    Bucket *bucket = bucketFor(address);
    pthread_mutex_lock(&bucket->mutex);
    Parked *first = bucket->head;
    while (first && first->address != address)
        first = first->next;
    UnparkResult result = { .didUnparkThread = first };
    if (first) {
        for (Parked *p = first->next; p && !result.mayHaveMoreThreads; p = p->next)
            result.mayHaveMoreThreads = p->address == address;
        take(bucket, first);
        double now = seconds();
        if (now > bucket->nextFairTime) {
            result.timeToBeFair = true;
            bucket->random ^= bucket->random << 13;
            bucket->random ^= bucket->random >> 7;
            bucket->random ^= bucket->random << 17;
            bucket->nextFairTime = now + (double)(bucket->random % 1000) * 1e-6;
        }
    }
    intptr_t token = callback(result, data);
    if (first) {
        first->token = token;
        first->unparked = true;
        pthread_cond_signal(&first->woken);
    }
    pthread_mutex_unlock(&bucket->mutex);
}

static void unparkAll(const void *address)
{
    Bucket *bucket = bucketFor(address);
    pthread_mutex_lock(&bucket->mutex);
    Parked *before = NULL;
    for (Parked *p = bucket->head; p;) {
        Parked *next = p->next;
        if (p->address == address) {
            if (before)
                before->next = next;
            else
                bucket->head = next;
            if (bucket->tail == p)
                bucket->tail = before;
            p->unparked = true;
            pthread_cond_signal(&p->woken);
        } else
            before = p;
        p = next;
    }
    pthread_mutex_unlock(&bucket->mutex);
}

static inline void pauseOnce(void)
{
#if defined(__x86_64__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ volatile("yield");
#endif
}

static bool shouldParkAfterSpinOnce(uint32_t *spinCount)
{
    uint32_t step = *spinCount;
    if (step >= pauseSteps + yieldSteps)
        return true;
    if (step < pauseSteps) {
        for (uint32_t remaining = 1u << step; remaining--;)
            pauseOnce();
    } else
        sched_yield();
    *spinCount = step + 1;
    return false;
}

static bool stillHeldAndParked(const void *address) { return atomic_load(&((const Lock *)address)->byte) == (isHeldBit | hasParkedBit); }

static void lockSlow(Lock *l)
{
    uint32_t spinCount = 0;
    for (;;) {
        uint8_t current = atomic_load(&l->byte);
        if (!(current & isHeldBit)) {
            if (atomic_compare_exchange_weak(&l->byte, &current, current | isHeldBit))
                return;
            continue;
        }
        if (!(current & hasParkedBit) && !shouldParkAfterSpinOnce(&spinCount))
            continue;
        if (!(current & hasParkedBit) && !atomic_compare_exchange_weak(&l->byte, &current, current | hasParkedBit))
            continue;
        intptr_t token;
        if (park(l, stillHeldAndParked, l, NULL, NULL, -1, &token) && token == DirectHandoff)
            return;
    }
}

typedef struct Unlocking { Lock *lock; bool fair; } Unlocking;

static intptr_t passOn(UnparkResult result, void *data)
{
    const Unlocking *unlocking = data;
    Lock *l = unlocking->lock;
    if (result.didUnparkThread && (unlocking->fair || result.timeToBeFair))
        return DirectHandoff;
    atomic_store_explicit(&l->byte, result.mayHaveMoreThreads ? hasParkedBit : 0, memory_order_seq_cst);
    return BargingOpportunity;
}

static void unlockSlow(Lock *l, bool fair)
{
    for (;;) {
        uint8_t old = atomic_load(&l->byte);
        if (!(old & isHeldBit)) {
            fputs("lokma: a lock that nobody holds was unlocked\n", stderr);
            abort();
        }
        if (old == isHeldBit) {
            if (atomic_compare_exchange_weak(&l->byte, &old, 0))
                return;
            continue;
        }
        Unlocking unlocking = { l, fair };
        unparkOne(l, passOn, &unlocking);
        return;
    }
}

void Lock_lock(Lock *l)
{
    uint8_t free = 0;
    if (!atomic_compare_exchange_weak_explicit(&l->byte, &free, isHeldBit, memory_order_acquire, memory_order_relaxed))
        lockSlow(l);
}

bool Lock_tryLock(Lock *l)
{
    uint8_t current = atomic_load_explicit(&l->byte, memory_order_relaxed);
    while (!(current & isHeldBit)) {
        if (atomic_compare_exchange_weak_explicit(&l->byte, &current, current | isHeldBit, memory_order_acquire, memory_order_relaxed))
            return true;
    }
    return false;
}

void Lock_unlock(Lock *l)
{
    uint8_t held = isHeldBit;
    if (!atomic_compare_exchange_weak_explicit(&l->byte, &held, 0, memory_order_release, memory_order_relaxed))
        unlockSlow(l, false);
}

void Lock_unlockFairly(Lock *l)
{
    uint8_t held = isHeldBit;
    if (!atomic_compare_exchange_weak_explicit(&l->byte, &held, 0, memory_order_release, memory_order_relaxed))
        unlockSlow(l, true);
}

bool Lock_isHeld(const Lock *l) { return atomic_load_explicit(&l->byte, memory_order_acquire) & isHeldBit; }

static bool markWaiting(const void *data)
{
    atomic_store(&((Condition *)data)->hasWaiters, 1);
    return true;
}

static void release(void *data) { Lock_unlock(data); }

static bool waitUntil(Condition *c, Lock *l, double deadline)
{
    bool notified = park(&c->hasWaiters, markWaiting, c, release, l, deadline, NULL);
    Lock_lock(l);
    return notified;
}

void Condition_wait(Condition *c, Lock *l) { waitUntil(c, l, -1); }

bool Condition_waitFor(Condition *c, Lock *l, double duration)
{
    if (!(duration > 0)) {
        Lock_unlock(l);
        Lock_lock(l);
        return false;
    }
    return waitUntil(c, l, isfinite(duration) ? seconds() + duration : -1);
}

static intptr_t noteRemaining(UnparkResult result, void *data)
{
    if (!result.mayHaveMoreThreads)
        atomic_store(&((Condition *)data)->hasWaiters, 0);
    return 0;
}

void Condition_notifyOne(Condition *c)
{
    if (atomic_load(&c->hasWaiters))
        unparkOne(&c->hasWaiters, noteRemaining, c);
}

void Condition_notifyAll(Condition *c)
{
    if (!atomic_load(&c->hasWaiters))
        return;
    atomic_store(&c->hasWaiters, 0);
    unparkAll(&c->hasWaiters);
}
