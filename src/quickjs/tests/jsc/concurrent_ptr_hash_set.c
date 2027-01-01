#include "../../jsc/wtf/ConcurrentPtrHashSet.h"
#include <stdlib.h>
#include <stdio.h>
#include <pthread.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); abort(); } } while (0)

enum { workers = 8, keys = 8192 };
static struct {
    ConcurrentPtrHashSet set;
    Lock lock;
    Condition start;
    unsigned ready;
    unsigned char keys[keys];
    unsigned char missing[keys];
    _Atomic unsigned wins[keys];
} concurrentPtrTest;

static void *concurrentPtrTest_insert(void *arg)
{
    unsigned id = *(unsigned *)arg;
    ConcurrentPtrHashSet *set = &concurrentPtrTest.set;
    Lock_lock(&concurrentPtrTest.lock);
    if (++concurrentPtrTest.ready == workers)
        Condition_notifyAll(&concurrentPtrTest.start);
    while (concurrentPtrTest.ready < workers)
        Condition_wait(&concurrentPtrTest.start, &concurrentPtrTest.lock);
    Lock_unlock(&concurrentPtrTest.lock);
    for (unsigned i = 0; i < keys; i++) {
        unsigned index = (i + id * (keys / workers)) % keys;
        void *key = &concurrentPtrTest.keys[index];
        if (ConcurrentPtrHashSet_add(set, key))
            atomic_fetch_add(&concurrentPtrTest.wins[index], 1);
        CHECK(ConcurrentPtrHashSet_contains(set, key));
        CHECK(!ConcurrentPtrHashSet_add(set, key));
        CHECK(!ConcurrentPtrHashSet_contains(set, &concurrentPtrTest.missing[index]));
    }
    return NULL;
}

int main(void)
{
    ConcurrentPtrHashSet *set = &concurrentPtrTest.set;
    ConcurrentPtrHashSet_deleteOldTables(set);
    ConcurrentPtrHashSet_clear(set);
    for (unsigned round = 0; round < 4; round++) {
        concurrentPtrTest.ready = 0;
        pthread_t threads[workers];
        unsigned ids[workers];
        CHECK(!ConcurrentPtrHashSet_contains(set, concurrentPtrTest.keys));
        for (unsigned i = 0; i < workers; i++) {
            ids[i] = round % 2 ? i : 0;
            CHECK(!pthread_create(&threads[i], NULL, concurrentPtrTest_insert, &ids[i]));
        }
        for (unsigned i = 0; i < workers; i++)
            CHECK(!pthread_join(threads[i], NULL));
        CHECK(set->table->older);
        ConcurrentPtrHashSet_deleteOldTables(set);
        CHECK(!set->table->older);
        for (unsigned i = 0; i < keys; i++) {
            CHECK(atomic_exchange(&concurrentPtrTest.wins[i], 0) == 1);
            CHECK(ConcurrentPtrHashSet_contains(set, &concurrentPtrTest.keys[i]));
            CHECK(!ConcurrentPtrHashSet_contains(set, &concurrentPtrTest.missing[i]));
        }
        ConcurrentPtrHashSet_clear(set);
    }
}
