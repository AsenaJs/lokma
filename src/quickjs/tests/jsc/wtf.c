/// The memory of a plan, its containers and the locks (the memory of a plan). Each container is driven by random operations beside the same thing in plain C. `refuse` fails the k-th
/// request to the system for every k and expects the process to end with its message.
#undef calloc
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef BUS_MCEERR_AO
#include <ucontext.h>
#endif

#include "wtf.h"
#include "../../jsc/wtf/Signals.h"
#include "../../jsc/wtf/Threading.h"

#define check(x) ((x) ? (void)0 : (fprintf(stderr, "wtf.c:%d: %s\n", __LINE__, #x), exit(1)))

static _Atomic long requests;
static long refused_at = -1;
static const Arena *watched;
static size_t peak;
void *wtfTestCalloc(size_t count, size_t size)
{
    if (atomic_fetch_add_explicit(&requests, 1, memory_order_relaxed) + 1 == refused_at)
        return NULL;
    if (watched && watched->bytes + count * size > peak)
        peak = watched->bytes + count * size;
    return calloc(count, size);
}

static uint64_t state;
static uint32_t below(uint32_t n)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state % n);
}

static void arena(uint32_t rounds)
{
    enum { most = 4000 };
    static struct { unsigned char *at; size_t size; unsigned char fill; } taken[most];
    Arena a;
    Arena_begin(&a);
    uint32_t count = 0;
    for (uint32_t i = 0; i < rounds && count < most; i++) {
        size_t size = below(20) ? below(200) : below(100000);
        unsigned char *at = Arena_allocate(&a, size);
        check(at && !((uintptr_t)at % 16));
        for (size_t j = 0; j < size; j++)
            check(!at[j]);
        if (size && !below(4)) {
            size_t longer = size + below(300);
            if (Arena_extend(&a, at, size, longer)) {
                for (size_t j = size; j < longer; j++)
                    check(!at[j]);
                size = longer;
            }
        }
        unsigned char fill = (unsigned char)(1 + below(255));
        memset(at, fill, size);
        taken[count].at = at;
        taken[count].size = size;
        taken[count].fill = fill;
        count++;
        if (!below(3)) {
            uint32_t gone = below(count);
            for (size_t j = 0; j < taken[gone].size; j++)
                check(taken[gone].at[j] == taken[gone].fill);
            Arena_giveBack(&a, taken[gone].at, taken[gone].size);
            taken[gone] = taken[--count];
        }
    }
    size_t sum = 0;
    for (uint32_t i = 0; i < count; i++) {
        sum += taken[i].size;
        for (size_t j = 0; j < taken[i].size; j++)
            check(taken[i].at[j] == taken[i].fill);
    }
    check(a.bytes >= sum);
    Arena_end(&a);
    check(!a.blocks && !a.ownBlocks && !a.bytes && !a.next);
}

static void vector(uint32_t rounds)
{
    enum { most = 3000 };
    static uint64_t plain[most];
    Arena a;
    Arena_begin(&a);
    Vector(uint64_t) v = { 0 }, other = { 0 };
    uint32_t size = 0;
    for (uint32_t i = 0; i < rounds; i++) {
        uint32_t what = below(16);
        if (what < 6 && size < most) {
            uint64_t value = size ? plain[below(size)] + below(9) : below(9);
            uint32_t from = size ? below(size) : 0;
            if (size && !below(3)) {
                value = plain[from];
                Vector_append(&a, &v, v.data[from]);
            } else if (!below(5)) {
                value = v.size;
                Vector_append(&a, &v, v.size);
            } else
                Vector_append(&a, &v, value);
            plain[size++] = value;
        } else if (what == 6 && size) {
            check(Vector_takeLast(&v) == plain[--size]);
        } else if (what == 7 && size) {
            Vector_removeLast(&v);
            size--;
        } else if (what == 8) {
            uint32_t to = size ? below(size + 1) : 0;
            Vector_shrink(&v, to);
            size = to;
        } else if (what == 9) {
            uint32_t to = below(most / 4);
            Vector_resize(&a, &v, to);
            for (uint32_t j = size; j < to; j++)
                plain[j] = 0;
            size = to;
        } else if (what == 10) {
            uint32_t wanted = below(most);
            uint32_t before = v.capacity;
            Vector_reserve(&a, &v, wanted);
            check(v.capacity == (wanted > before ? wanted : before));
        } else {
            Vector_append(&a, &other, i);
        }
        check(v.size == size && v.size <= v.capacity);
        if (size)
            check(Vector_last(&v) == plain[size - 1]);
        if (!below(50)) {
            Vector_for(&v, j)
                check(v.data[j] == plain[j]);
        }
    }
    Vector(uint32_t) w = { 0 };
    uint32_t expected[] = { 16, 21, 27, 34, 43 };
    uint32_t step = 0, last = 0;
    for (uint32_t i = 0; i < 40; i++) {
        Vector_append(&a, &w, i);
        if (i % 3)
            Vector_append(&a, &other, i);
        Vector_for(&w, j)
            check(w.data[j] == j);
        if (w.capacity != last) {
            check(step < 5 && w.capacity == expected[step]);
            step++;
            last = w.capacity;
        }
    }
    check(step == 5);
    Vector_resize(&a, &w, 100);
    check(w.capacity == 100 && w.data[39] == 39 && !w.data[40] && !w.data[99]);
    Arena_end(&a);
}

static void bitvectorEnds(void)
{
    Arena a;
    Arena_begin(&a);
    for (uint32_t bits = 1; bits < 200; bits++) {
        BitVector b = { 0 };
        for (uint32_t i = 0; i < bits; i++)
            check(!BitVector_set(&a, &b, i));
        for (uint32_t from = 0; from < bits + 70; from++) {
            check(BitVector_find(&b, from, false) == bits);
            check(BitVector_find(&b, from, true) == (from < bits ? from : bits));
        }
        check(!BitVector_get(&b, bits) && !BitVector_clear(&b, bits));
    }
    Arena_end(&a);
}

static void bitvector(uint32_t rounds)
{
    enum { most = 700 };
    static bool plain[2][most];
    uint32_t bits[2] = { 0, 0 };
    Arena a;
    Arena_begin(&a);
    BitVector b[2] = { { 0 }, { 0 } };
    memset(plain, 0, sizeof plain);
    for (uint32_t r = 0; r < rounds; r++) {
        uint32_t x = below(2), y = !x, i = below(most - 1), what = below(12);
        if (what < 4) {
            check(BitVector_set(&a, &b[x], i) == plain[x][i]);
            plain[x][i] = true;
            if (i + 1 > bits[x])
                bits[x] = i + 1;
        } else if (what < 6) {
            check(BitVector_clear(&b[x], i) == plain[x][i]);
            plain[x][i] = false;
        } else if (what == 6) {
            bool changed = false;
            for (uint32_t j = 0; j < most; j++) {
                changed |= plain[y][j] && !plain[x][j];
                plain[x][j] |= plain[y][j];
            }
            if (bits[y] > bits[x])
                bits[x] = bits[y];
            check(BitVector_merge(&a, &b[x], &b[y]) == changed);
        } else if (what == 7) {
            for (uint32_t j = 0; j < most; j++)
                plain[x][j] &= plain[y][j];
            BitVector_filter(&b[x], &b[y]);
        } else if (what == 8) {
            for (uint32_t j = 0; j < most; j++)
                plain[x][j] &= !plain[y][j];
            BitVector_exclude(&b[x], &b[y]);
        } else if (what == 9) {
            BitVector_ensure(&a, &b[x], i);
            if (i > bits[x])
                bits[x] = i;
        } else if (what == 10 && !below(8)) {
            b[x] = (BitVector){ 0 };
            memset(plain[x], 0, sizeof plain[x]);
            bits[x] = 0;
        }
        check(b[x].bits == bits[x]);
        check(BitVector_get(&b[x], i) == plain[x][i]);
        bool value = below(2);
        uint32_t expected = i < bits[x] ? i : bits[x];
        while (expected < bits[x] && plain[x][expected] != value)
            expected++;
        check(BitVector_find(&b[x], i, value) == expected);
    }
    Arena_end(&a);
}

static void hashmap(uint32_t rounds)
{
    enum { most = 600 };
    static struct { uint64_t key, value; } plain[most];
    uint32_t size = 0;
    Arena a;
    Arena_begin(&a);
    HashMap m = { 0 };
    check(!HashMap_find(&m, 5) && !HashMap_remove(&m, 5));
    for (uint32_t r = 0; r < rounds; r++) {
        uint64_t key = below(3) ? below(most) : (uint64_t)below(most) << 40;
        uint32_t at = 0;
        while (at < size && plain[at].key != key)
            at++;
        bool found = at < size;
        uint32_t what = below(10);
        if (what < 5 && (found || size < most)) {
            uint64_t value = state;
            bool is_new;
            uint64_t *slot = HashMap_add(&a, &m, key, value, &is_new);
            check(is_new == !found);
            if (!found) {
                plain[size].key = key;
                plain[size].value = value;
                size++;
            }
            check(*slot == plain[at].value);
            if (!below(4))
                plain[at].value = ++*slot;
        } else if (what < 8) {
            check(HashMap_remove(&m, key) == found);
            if (found) {
                memmove(&plain[at], &plain[at + 1], (size - at - 1) * sizeof *plain);
                size--;
            }
        } else {
            uint64_t *slot = HashMap_find(&m, key);
            check(!slot == !found);
            if (found)
                check(*slot == plain[at].value);
        }
        check(m.size == size);
        if (!below(40)) {
            for (uint32_t i = 0; i < size; i++) {
                check(m.entries[i].key == plain[i].key && m.entries[i].value == plain[i].value);
                uint64_t *slot = HashMap_find(&m, plain[i].key);
                check(slot == &m.entries[i].value);
            }
        }
    }
    while (size) {
        check(HashMap_remove(&m, plain[0].key));
        size--;
        memmove(plain, plain + 1, size * sizeof *plain);
        for (uint32_t i = 0; i < size; i++) {
            check(m.entries[i].key == plain[i].key);
            check(HashMap_find(&m, plain[i].key) == &m.entries[i].value);
        }
    }
    HashSet s = { 0 };
    check(HashSet_add(&a, &s, 0) && !HashSet_add(&a, &s, 0) && HashSet_contains(&s, 0) && !HashSet_contains(&s, 1));
    check(HashSet_remove(&s, 0) && !HashSet_contains(&s, 0) && !s.size);
    Arena_end(&a);
}

typedef struct Register { uint64_t index, refCount; } Register;

static void segments(uint32_t rounds)
{
    enum { most = 500 };
    static uint64_t plain[most];
    static Register *place[most];
    uint32_t size = 0, seen = 0;
    Arena a;
    Arena_begin(&a);
    SegmentedVector(Register, 32) v = { 0 };
    Vector(uint32_t) noise = { 0 };
    for (uint32_t r = 0; r < rounds; r++) {
        uint32_t what = below(10);
        if (what < 5 && size < most) {
            Register *at = SegmentedVector_append(&a, &v, ((Register){ state, v.size }));
            check(at->refCount == size);
            plain[size] = at->index;
            if (size < seen)
                check(at == place[size]);
            else
                place[seen++] = at;
            size++;
        } else if (what < 7 && size) {
            SegmentedVector_removeLast(&v);
            size--;
        } else if (what == 7 && !below(4)) {
            uint32_t to = size + below(most - size + 1);
            SegmentedVector_grow(&a, &v, to);
            for (; size < to; size++) {
                Register *at = SegmentedVector_at(&v, size);
                check(!at->index && !at->refCount);
                plain[size] = 0;
                if (size < seen)
                    check(at == place[size]);
                else
                    place[seen++] = at;
            }
        } else
            Vector_append(&a, &noise, r);
        check(v.size == size);
        if (size) {
            uint32_t i = below(size);
            check(SegmentedVector_at(&v, i) == place[i] && place[i]->index == plain[i]);
            check(SegmentedVector_last(&v)->index == plain[size - 1]);
        }
    }
    Arena_end(&a);
}

static Lock lock, other;
static Condition ready, drained;
static uint64_t counter, queued, produced, consumed;
static bool finished;
static _Atomic int inside;

static void *count(void *unused)
{
    (void)unused;
    for (uint32_t i = 0; i < 20000; i++) {
        if (i % 7 == 0) {
            while (!Lock_tryLock(&lock))
                ;
        } else
            Lock_lock(&lock);
        check(!atomic_fetch_add(&inside, 1));
        check(Lock_isHeld(&lock));
        uint64_t was = counter;
        if (i % 1000 == 0)
            usleep(100);
        counter = was + 1;
        check(atomic_fetch_sub(&inside, 1) == 1);
        if (i % 5 == 0)
            Lock_unlockFairly(&lock);
        else
            Lock_unlock(&lock);
    }
    return NULL;
}

static void *consume(void *unused)
{
    (void)unused;
    Lock_lock(&other);
    for (;;) {
        while (!queued && !finished)
            Condition_wait(&ready, &other);
        check(Lock_isHeld(&other));
        if (!queued)
            break;
        queued--;
        consumed++;
        if (!queued)
            Condition_notifyAll(&drained);
    }
    Lock_unlock(&other);
    return NULL;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static void locks(void)
{
    pthread_t threads[8];
    for (uint32_t i = 0; i < 8; i++)
        check(!pthread_create(&threads[i], NULL, count, NULL));
    for (uint32_t i = 0; i < 8; i++)
        pthread_join(threads[i], NULL);
    check(counter == 8 * 20000);
    check(!atomic_load(&lock.byte));

    for (uint32_t i = 0; i < 4; i++)
        check(!pthread_create(&threads[i], NULL, consume, NULL));
    Lock_lock(&other);
    for (uint32_t i = 0; i < 20000; i++) {
        queued++;
        produced++;
        Condition_notifyOne(&ready);
        if (i % 16 == 0) {
            while (queued)
                Condition_wait(&drained, &other);
        }
    }
    finished = true;
    Condition_notifyAll(&ready);
    Lock_unlock(&other);
    for (uint32_t i = 0; i < 4; i++)
        pthread_join(threads[i], NULL);
    check(consumed == produced && !queued);

    Condition never = { 0 };
    Lock_lock(&other);
    double begun = now();
    check(!Condition_waitFor(&never, &other, 0.05));
    check(now() - begun >= 0.049 && now() - begun < 2);
    check(Lock_isHeld(&other));
    check(!Condition_waitFor(&never, &other, 0));
    check(Lock_isHeld(&other));
    Lock_unlock(&other);
    check(!Lock_isHeld(&other));
}

static void workload(void)
{
    Arena a;
    Arena_begin(&a);
    Vector(uint64_t) v = { 0 };
    HashMap m = { 0 };
    BitVector b = { 0 };
    SegmentedVector(Register, 32) s = { 0 };
    for (uint32_t i = 0; i < 3000; i++) {
        Vector_append(&a, &v, i);
        HashMap_add(&a, &m, i, i, NULL);
        BitVector_set(&a, &b, i * 7);
        SegmentedVector_append(&a, &s, ((Register){ i, 0 }));
        if (i % 100 == 0)
            Arena_allocate(&a, i * 40);
    }
    Arena_end(&a);
}

static void growth(void)
{
    Arena a;
    Arena_begin(&a);
    Vector(uint64_t) v = { 0 };
    peak = 0;
    watched = &a;
    for (uint32_t i = 0; i < 100000; i++)
        Vector_append(&a, &v, i);
    watched = NULL;
    Vector_for(&v, i)
        check(v.data[i] == i);
    check(a.bytes >= (size_t)v.capacity * 8 && a.bytes < (size_t)v.capacity * 8 + 200000);
    printf("a vector of 100000 words, 800000 bytes: %zu bytes of arena at the end, %zu at the peak\n", a.bytes, peak);
    Arena_end(&a);
    HashMap m = { 0 };
    for (uint32_t i = 0; i < 100000; i++)
        HashMap_add(&a, &m, i, i, NULL);
    check(a.bytes < (size_t)m.capacity * 24 + 200000);
    printf("a map of 100000 entries, 1600000 bytes: %zu bytes of arena\n", a.bytes);
    Arena_end(&a);
    BitVector b = { 0 };
    for (uint32_t i = 0; i < 6400000; i += 64)
        BitVector_set(&a, &b, i);
    check(a.bytes < 131072 * 8 + 200000);
    printf("6400000 bits, 800000 bytes: %zu bytes of arena\n", a.bytes);
    Arena_end(&a);
}

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
static void keepVector(Arena *a, uint32_t size)
{
    Vector(uint64_t) v = { 0 };
    do
        Vector_append(a, &v, 1);
    while (v.size < size || v.size < v.capacity);
    volatile uint64_t *kept = &v.data[v.size / 2];
    (void)*kept;
    Vector_append(a, &v, 2);
    (void)*kept;
}

static void keepHashMap(Arena *a, uint32_t size)
{
    HashMap m = { 0 };
    uint64_t key = 0;
    do
        HashMap_add(a, &m, key++, 1, NULL);
    while (m.size < size || m.size < m.capacity);
    volatile uint64_t *kept = HashMap_find(&m, key / 2);
    (void)*kept;
    HashMap_add(a, &m, key, 1, NULL);
    (void)*kept;
}

static void keepHashSet(Arena *a, uint32_t size)
{
    HashSet s = { 0 };
    uint64_t key = 0;
    do
        HashSet_add(a, &s, key++);
    while (s.size < size || s.size < s.capacity);
    volatile uint64_t *kept = &s.entries[s.size / 2].key;
    (void)*kept;
    HashSet_add(a, &s, key);
    (void)*kept;
}

static void keepBitVector(Arena *a, uint32_t size)
{
    BitVector b = { 0 };
    uint32_t bits = 64;
    while (bits < size * 64)
        bits *= 2;
    BitVector_ensure(a, &b, bits);
    volatile uint64_t *kept = &b.words[bits / 128];
    (void)*kept;
    BitVector_set(a, &b, bits);
    (void)*kept;
}

static void stale(const char *name, void (*keep)(Arena *, uint32_t), uint32_t size, const char *expected)
{
    int pipes[2];
    check(!pipe(pipes));
    fflush(stdout);
    pid_t child = fork();
    check(child >= 0);
    if (!child) {
        dup2(pipes[1], 2);
        close(pipes[0]);
        Arena a;
        Arena_begin(&a);
        keep(&a, size);
        _exit(0);
    }
    close(pipes[1]);
    char said[16000] = { 0 };
    size_t got = 0;
    char rest[4096];
    for (ssize_t part; (part = read(pipes[0], rest, sizeof rest)) > 0;) {
        size_t kept = (size_t)part < sizeof said - 1 - got ? (size_t)part : sizeof said - 1 - got;
        memcpy(said + got, rest, kept);
        got += kept;
    }
    close(pipes[0]);
    int status;
    check(waitpid(child, &status, 0) == child);
    check(status && strstr(said, expected));
    printf("an address kept in a %s across a growth at %u: %s\n", name, size, expected);
}
#define HAS_STALE 1
#endif
#endif

static void refuse(void)
{
    requests = 0;
    refused_at = -1;
    workload();
    long all = atomic_load(&requests);
    check(all > 10);
    for (long k = 1; k <= all; k++) {
        int pipes[2];
        check(!pipe(pipes));
        pid_t child = fork();
        check(child >= 0);
        if (!child) {
            dup2(pipes[1], 2);
            close(pipes[0]);
            requests = 0;
            refused_at = k;
            workload();
            _exit(0);
        }
        close(pipes[1]);
        char said[4000] = { 0 };
        size_t got = 0;
        for (ssize_t part; got < sizeof said - 1 && (part = read(pipes[0], said + got, sizeof said - 1 - got)) > 0;)
            got += (size_t)part;
        close(pipes[0]);
        int status;
        check(waitpid(child, &status, 0) == child);
        check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
        if (!strstr(said, "lokma: out of memory: memory of a compile"))
            fprintf(stderr, "request %ld of %ld: status %x, said: %s\n", k, all, status, said);
        check(strstr(said, "lokma: out of memory: memory of a compile"));
    }
    refused_at = -1;
    printf("refused %ld requests one by one\n", all);
}

static void vectorOverflow(bool segmented)
{
    int pipes[2];
    check(!pipe(pipes));
    fflush(stdout);
    pid_t child = fork();
    check(child >= 0);
    if (!child) {
        dup2(pipes[1], 2);
        close(pipes[0]);
        Arena a;
        Arena_begin(&a);
        uint8_t dummy = 0;
        Vector(uint8_t) v = { .data = &dummy, .size = UINT32_MAX, .capacity = UINT32_MAX };
        if (segmented) {
            SegmentedVector(uint8_t, 32) full = { .size = UINT32_MAX };
            SegmentedVector_append(&a, &full, 1);
        } else
            Vector_append(&a, &v, 1);
        _exit(0);
    }
    close(pipes[1]);
    char said[4000] = { 0 };
    size_t got = 0;
    for (ssize_t part; got < sizeof said - 1 && (part = read(pipes[0], said + got, sizeof said - 1 - got)) > 0;)
        got += (size_t)part;
    close(pipes[0]);
    int status;
    check(waitpid(child, &status, 0) == child);
    check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    check(strstr(said, "lokma: out of memory: a vector of a compile is too large"));
}

static Lock cancelLock;
static Condition cancelCond, readyCond;
static unsigned cancelReady;
static bool cancelDone;

static void *cancelWaiter(void *unused)
{
    (void)unused;
    Lock_lock(&cancelLock);
    cancelReady++;
    Condition_notifyOne(&readyCond);
    while (!cancelDone)
        Condition_wait(&cancelCond, &cancelLock);
    Lock_unlock(&cancelLock);
    return NULL;
}

static void lockCancelAndFork(void)
{
    cancelLock = (Lock){ 0 };
    cancelCond = (Condition){ 0 };
    cancelReady = 0;
    cancelDone = false;
    pthread_t waiter, other;
    check(!pthread_create(&waiter, NULL, cancelWaiter, NULL));
    check(!pthread_create(&other, NULL, cancelWaiter, NULL));
    Lock_lock(&cancelLock);
    while (cancelReady != 2)
        Condition_wait(&readyCond, &cancelLock);
    check(atomic_load(&cancelCond.hasWaiters));
    fflush(stdout);
    pid_t child = fork();
    check(child >= 0);
    if (!child) {
        Condition_notifyOne(&cancelCond);
        check(!atomic_load(&cancelCond.hasWaiters));
        check(!Condition_waitFor(&cancelCond, &cancelLock, 0.005));
        Lock_unlock(&cancelLock);
        _exit(0);
    }
    check(!pthread_cancel(waiter));
    void *result;
    check(!pthread_join(waiter, &result) && result == PTHREAD_CANCELED);
    cancelDone = true;
    Condition_notifyAll(&cancelCond);
    Lock_unlock(&cancelLock);
    check(!pthread_join(other, NULL));
    Lock_lock(&cancelLock);
    check(Lock_isHeld(&cancelLock));
    Lock_unlock(&cancelLock);
    int status;
    check(waitpid(child, &status, 0) == child);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

typedef struct ThreadWorkerState {
    Lock lock;
    Condition cond;
    Thread *thread;
    bool registered, reregister, reregistered, stop, blockAgain, blockedAgain;
} ThreadWorkerState;

static void *blockedWorker(void *opaque)
{
    ThreadWorkerState *s = opaque;
    sigset_t blocked;
    sigemptyset(&blocked);
#ifdef SIGPWR
    sigaddset(&blocked, SIGPWR);
#endif
    check(!pthread_sigmask(SIG_BLOCK, &blocked, NULL));
    Thread *self = Thread_currentSingleton();
    Thread_ref(self);
    Lock_lock(&s->lock);
    s->thread = self;
    s->registered = true;
    Condition_notifyAll(&s->cond);
    while (!s->reregister)
        Condition_wait(&s->cond, &s->lock);
    Lock_unlock(&s->lock);
    check(Thread_currentSingleton() == self);
    Lock_lock(&s->lock);
    s->reregistered = true;
#ifdef SIGPWR
    Condition_notifyAll(&s->cond);
    while (!s->blockAgain)
        Condition_wait(&s->cond, &s->lock);
    check(!pthread_sigmask(SIG_BLOCK, &blocked, NULL));
    s->blockedAgain = true;
#endif
    Condition_notifyAll(&s->cond);
    while (!s->stop)
        Condition_wait(&s->cond, &s->lock);
    Lock_unlock(&s->lock);
    return NULL;
}

typedef struct ProbeResult {
    Thread *target;
    bool ran;
    bool stackOk;
} ProbeResult;

static void probeMessage(void *opaque, const PlatformRegisters *registers)
{
    int previous;
    check(!pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &previous));
    check(previous == PTHREAD_CANCEL_DISABLE);
    ProbeResult *r = opaque;
    r->ran = true;
    r->stackOk = registers->instructionPointer != NULL && StackBounds_contains(Thread_stack(r->target), registers->stackPointer);
}

static void *simpleWorker(void *opaque)
{
    ThreadWorkerState *s = opaque;
    Thread *self = Thread_currentSingleton();
    Thread_ref(self);
    Lock_lock(&s->lock);
    s->thread = self;
    s->registered = true;
    Condition_notifyAll(&s->cond);
    while (!s->stop)
        Condition_wait(&s->cond, &s->lock);
    Lock_unlock(&s->lock);
    return NULL;
}

#ifdef __linux__
static _Atomic(Thread *) cancelTarget;
static _Atomic bool resumeTarget;

static void *pendingCancellation(void *opaque)
{
    (void)opaque;
    Thread *self = Thread_currentSingleton();
    Thread_ref(self);
    atomic_store(&cancelTarget, self);
    while (!atomic_load(&resumeTarget)) { }
    pthread_testcancel();
    return NULL;
}

static void resumeCancelled(void *opaque, const PlatformRegisters *registers)
{
    (void)opaque;
    (void)registers;
    atomic_store(&resumeTarget, true);
}

static void cancelDuringSuspension(void)
{
    pthread_t worker;
    check(!pthread_create(&worker, NULL, pendingCancellation, NULL));
    Thread *target;
    while (!(target = atomic_load(&cancelTarget))) { }
    check(!pthread_cancel(worker));
    alarm(5);
    check(Thread_sendMessage(target, resumeCancelled, NULL));
    void *result;
    check(!pthread_join(worker, &result) && result == PTHREAD_CANCELED);
    alarm(0);
    Thread_deref(target);
}
#endif

static void threadingTests(void)
{
    fflush(stdout);
    pid_t child = fork();
    check(child >= 0);
    if (!child) {
        ThreadWorkerState s = { 0 };
        pthread_t worker;
        check(!pthread_create(&worker, NULL, blockedWorker, &s));
        Lock_lock(&s.lock);
        while (!s.registered)
            Condition_wait(&s.cond, &s.lock);
        Lock_unlock(&s.lock);

        ProbeResult beforeInit = { .target = s.thread };
        check(!Thread_sendMessage(s.thread, probeMessage, &beforeInit) && !beforeInit.ran);

        check(Thread_initializeSuspension());

        ProbeResult blocked = { .target = s.thread };
        check(!Thread_sendMessage(s.thread, probeMessage, &blocked) && !blocked.ran);

        Lock_lock(&s.lock);
        s.reregister = true;
        Condition_notifyAll(&s.cond);
        while (!s.reregistered)
            Condition_wait(&s.cond, &s.lock);
        Lock_unlock(&s.lock);

        ProbeResult afterUnblock = { .target = s.thread };
        check(Thread_sendMessage(s.thread, probeMessage, &afterUnblock) && afterUnblock.ran && afterUnblock.stackOk);

        Thread_prepareFork();
        pid_t inherited = fork();
        check(inherited >= 0);
        if (!inherited) {
            Thread_childAfterFork();
            check(!Thread_sendMessage(s.thread, probeMessage, &beforeInit) && !beforeInit.ran);
            _exit(0);
        }
        Thread_parentAfterFork();
        int inheritedStatus;
        check(waitpid(inherited, &inheritedStatus, 0) == inherited);
        check(WIFEXITED(inheritedStatus) && WEXITSTATUS(inheritedStatus) == 0);

        Lock_lock(&s.lock);
#ifdef SIGPWR
        s.blockAgain = true;
        Condition_notifyAll(&s.cond);
        while (!s.blockedAgain)
            Condition_wait(&s.cond, &s.lock);
        Lock_unlock(&s.lock);
        check(!Thread_sendMessage(s.thread, probeMessage, &blocked) && !blocked.ran);
        Lock_lock(&s.lock);
#endif
        s.stop = true;
        Condition_notifyAll(&s.cond);
        Lock_unlock(&s.lock);
        check(!pthread_join(worker, NULL));
        Thread_deref(s.thread);

#ifdef __linux__
        cancelDuringSuspension();
#endif
        Thread_prepareFork();
        pid_t grand = fork();
        check(grand >= 0);
        if (!grand) {
            Thread_childAfterFork();
            ThreadWorkerState gs = { 0 };
            pthread_t gworker;
            check(!pthread_create(&gworker, NULL, simpleWorker, &gs));
            Lock_lock(&gs.lock);
            while (!gs.registered)
                Condition_wait(&gs.cond, &gs.lock);
            Lock_unlock(&gs.lock);
            ProbeResult afterFork = { .target = gs.thread };
            check(Thread_sendMessage(gs.thread, probeMessage, &afterFork) && afterFork.ran && afterFork.stackOk);
            Lock_lock(&gs.lock);
            gs.stop = true;
            Condition_notifyAll(&gs.cond);
            Lock_unlock(&gs.lock);
            check(!pthread_join(gworker, NULL));
            Thread_deref(gs.thread);
            _exit(0);
        }
        Thread_parentAfterFork();
        int gstatus;
        check(waitpid(grand, &gstatus, 0) == grand);
        check(WIFEXITED(gstatus) && WEXITSTATUS(gstatus) == 0);
        _exit(0);
    }
    int status;
    check(waitpid(child, &status, 0) == child);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void *guardedPage;
static size_t guardedPageSize;
static volatile sig_atomic_t faultHandlerCalls;

static bool unprotectFaultHandler(const PlatformRegisters *registers)
{
    faultHandlerCalls++;
    if (!registers->instructionPointer || !guardedPage)
        return false;
    return mprotect(guardedPage, guardedPageSize, PROT_READ | PROT_WRITE) == 0;
}

static bool rejectFaultHandler(const PlatformRegisters *registers)
{
    (void)registers;
    faultHandlerCalls++;
    return false;
}

static volatile sig_atomic_t priorHandlerCalls;
static volatile sig_atomic_t priorSigInfoCalls;

static void priorPlainHandler(int signal)
{
    (void)signal;
    priorHandlerCalls++;
}

static void priorSigInfoHandler(int signal, siginfo_t *info, void *context)
{
    (void)signal;
    (void)info;
    (void)context;
    priorSigInfoCalls++;
}

static void signalsTests(void)
{
    fflush(stdout);
#ifdef BUS_MCEERR_AO
    pid_t asynchronous = fork();
    check(asynchronous >= 0);
    if (!asynchronous) {
        struct sigaction action = { .sa_handler = SIG_DFL };
        sigemptyset(&action.sa_mask);
        check(!sigaction(SIGBUS, &action, NULL));
        check(activateAccessFaultHandler(rejectFaultHandler));
        check(!sigaction(SIGBUS, NULL, &action));
        siginfo_t info = { .si_signo = SIGBUS, .si_code = BUS_MCEERR_AO };
        ucontext_t context = { 0 };
        action.sa_sigaction(SIGBUS, &info, &context);
        _exit(1);
    }
    int asynchronousStatus;
    check(waitpid(asynchronous, &asynchronousStatus, 0) == asynchronous);
    check(WIFSIGNALED(asynchronousStatus) && WTERMSIG(asynchronousStatus) == SIGBUS);
#endif
    pid_t child1 = fork();
    check(child1 >= 0);
    if (!child1) {
        struct sigaction ignore = { .sa_handler = SIG_IGN, .sa_flags = SA_SIGINFO };
        sigemptyset(&ignore.sa_mask);
        check(!sigaction(SIGSEGV, &ignore, NULL));
        guardedPageSize = (size_t)sysconf(_SC_PAGESIZE);
        guardedPage = mmap(NULL, guardedPageSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        check(guardedPage != MAP_FAILED);
        faultHandlerCalls = 0;
        check(activateAccessFaultHandler(unprotectFaultHandler));
        check(!raise(SIGSEGV));
        check(faultHandlerCalls == 0);
#ifdef SIGPWR
        sigset_t power;
        sigemptyset(&power);
        sigaddset(&power, SIGPWR);
        check(!pthread_sigmask(SIG_BLOCK, &power, NULL));
        check(!raise(SIGPWR));
#endif
        volatile unsigned char byte = *(volatile unsigned char *)guardedPage;
#ifdef SIGPWR
        check(!sigpending(&power) && sigismember(&power, SIGPWR));
#endif
        (void)byte;
        check(faultHandlerCalls == 1);
        munmap(guardedPage, guardedPageSize);
        _exit(0);
    }
    int status1;
    check(waitpid(child1, &status1, 0) == child1);
    check(WIFEXITED(status1) && WEXITSTATUS(status1) == 0);

    fflush(stdout);
    pid_t child2 = fork();
    check(child2 >= 0);
    if (!child2) {
        struct sigaction dfl = { .sa_handler = SIG_DFL };
        sigemptyset(&dfl.sa_mask);
        check(!sigaction(SIGSEGV, &dfl, NULL));
        faultHandlerCalls = 0;
        check(activateAccessFaultHandler(rejectFaultHandler));
        raise(SIGSEGV);
        _exit(0);
    }
    int status2;
    check(waitpid(child2, &status2, 0) == child2);
    check(WIFSIGNALED(status2) && WTERMSIG(status2) == SIGSEGV);

    fflush(stdout);
    pid_t child3 = fork();
    check(child3 >= 0);
    if (!child3) {
        struct sigaction plain = { .sa_handler = priorPlainHandler, .sa_flags = SA_NODEFER | SA_RESTART | SA_RESETHAND };
        sigemptyset(&plain.sa_mask);
        sigaddset(&plain.sa_mask, SIGUSR1);
        check(!sigaction(SIGSEGV, &plain, NULL));
        struct sigaction infoAction = { .sa_sigaction = priorSigInfoHandler, .sa_flags = SA_SIGINFO };
        sigemptyset(&infoAction.sa_mask);
        check(!sigaction(SIGBUS, &infoAction, NULL));
        priorHandlerCalls = 0;
        priorSigInfoCalls = 0;
        faultHandlerCalls = 0;
        check(activateAccessFaultHandler(rejectFaultHandler));
        struct sigaction active;
        check(!sigaction(SIGSEGV, NULL, &active) && (active.sa_flags & SA_RESTART) && (active.sa_flags & SA_NODEFER));
        check(sigismember(&active.sa_mask, SIGUSR1) && !sigismember(&active.sa_mask, SIGUSR2));
        check(!raise(SIGSEGV));
        check(!raise(SIGBUS));
        check(faultHandlerCalls == 0 && priorHandlerCalls == 1 && priorSigInfoCalls == 1);
        pid_t again = fork();
        check(again >= 0);
        if (!again) {
            raise(SIGSEGV);
            _exit(0);
        }
        int againStatus;
        check(waitpid(again, &againStatus, 0) == again);
        check(WIFSIGNALED(againStatus) && WTERMSIG(againStatus) == SIGSEGV);
        _exit(0);
    }
    int status3;
    check(waitpid(child3, &status3, 0) == child3);
    check(WIFEXITED(status3) && WEXITSTATUS(status3) == 0);
}

static void measure(void)
{
    enum { allocations = 4000000 };
    Arena a;
    double best = 1e9;
    for (uint32_t run = 0; run < 7; run++) {
        double begun = now();
        for (uint32_t plan = 0; plan < 40; plan++) {
            Arena_begin(&a);
            for (uint32_t i = 0; i < allocations / 40; i++)
                *(char *)Arena_allocate(&a, 16 + (i & 7) * 16) = 1;
            Arena_end(&a);
        }
        double each = (now() - begun) / allocations * 1e9;
        if (each < best)
            best = each;
    }
    printf("an allocation of 16 to 128 bytes: %.1f ns (best of 7 runs of %d)\n", best, allocations);
}

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "all";
    if (!strcmp(what, "measure")) {
        measure();
        return 0;
    }
    bitvectorEnds();
    for (uint64_t seed = 1; seed <= 20; seed++) {
        state = seed * 0x9e3779b97f4a7c15u;
        arena(600);
        vector(4000);
        bitvector(4000);
        hashmap(4000);
        segments(4000);
    }
    printf("containers agree with plain C\n");
#ifndef WTF_NO_LOCKS
    for (uint32_t i = 0; i < 5; i++) {
        counter = queued = produced = consumed = 0;
        finished = false;
        locks();
    }
    printf("locks hold\n");
    lockCancelAndFork();
    printf("locks survive cancel and fork\n");
#endif
    Arena mixed;
    Arena_begin(&mixed);
    void *small = Arena_allocate(&mixed, 16);
    Arena_allocate(&mixed, 8192);
    check(!Arena_extend(&mixed, small, 16, 32));
    SegmentedVector(uint8_t, 32) large = { 0 };
    check(SegmentedVector_segmentsFor(&large, UINT32_MAX) == UINT32_MAX / 32 + 1);
    Arena_end(&mixed);
    vectorOverflow(false);
    vectorOverflow(true);
    printf("vector overflow aborts cleanly\n");
    threadingTests();
    printf("threading suspension and fork hold\n");
    signalsTests();
    printf("signals fault and chaining hold\n");
    growth();
#ifdef HAS_STALE
    static const struct { const char *name; void (*keep)(Arena *, uint32_t); } keepers[] = {
        { "Vector", keepVector }, { "HashMap", keepHashMap }, { "HashSet", keepHashSet }, { "BitVector", keepBitVector }
    };
    for (uint32_t i = 0; i < 4; i++) {
        stale(keepers[i].name, keepers[i].keep, 8, "use-after-poison");
        stale(keepers[i].name, keepers[i].keep, 5000, "heap-use-after-free");
    }
#endif
    fflush(stdout);
    refuse();
    return 0;
}
