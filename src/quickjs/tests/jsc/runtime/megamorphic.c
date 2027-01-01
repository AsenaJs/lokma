/// MegamorphicCache.c by itself: megamorphic <seed> <steps>. A second cache, written from the description with numbers typed by hand, says which entry has to be found and what it has to answer.
/// Names die, and their numbers are given to other names; every count of a name is compared with the entries that hold it.
#include "MegamorphicCache.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) ((x) ? (void)++checks : (fprintf(stderr, "WRONG line %d step %llu: %s\n", __LINE__, (unsigned long long)step, #x), abort()))
enum { structures = 80, names = 56, firstName = 700, kinds = 4 };
static uint64_t checks, step, found, foundInSecond, reused, wraps, collections, aged, state;
static uint32_t rnd(uint32_t below) { return state ^= state << 13, state ^= state >> 7, state ^= state << 17, (uint32_t)((state >> 20) % below); }

static int counts[names], identity[names];
static bool isAlive[names];
static MegamorphicCache *slot;
static void (*endPass)(VM *, CollectionScope);
static VM *vm = (VM *)&slot;
JSAtom JS_DupAtomRT(VM *v, JSAtom name)
{
    CHECK(v == vm && name - firstName < names && counts[name - firstName] > 0);
    return ++counts[name - firstName], name;
}
void JS_FreeAtomRT(VM *v, JSAtom name) { CHECK(v == vm && name - firstName < names && counts[name - firstName] > 0), --counts[name - firstName]; }
MegamorphicCache **VM_megamorphicCacheSlot(VM *v) { return CHECK(v == vm), &slot; }
void Heap_registerEndOfCollectionPass(EndOfCollectionPass pass, void (*run)(VM *, CollectionScope)) { CHECK(pass == End_vm), endPass = run; }

typedef struct Answer { uint32_t a, b; int32_t encoded; const void *holder; } Answer;
typedef struct Truth { uint32_t generation; int identity; Answer answer; } Truth;
typedef struct Place { uint32_t generation; int s, n; } Place;
static Truth truth[kinds][structures][names];
static Place first[kinds][2048], second[kinds][512];
static const uint32_t firstSize[kinds] = { 2048, 2048, 512, 256 }, secondSize[kinds] = { 512, 512, 128, 64 }, firstShift[kinds] = { 15, 15, 13, 15 }, secondShift[kinds] = { 13, 13, 11, 13 };
static uint32_t generation = 1, ids[structures];
static uint16_t epoch = 1;
static uint32_t firstOf(int k, int s, int n)
{
    uint32_t hash = (uint32_t)(((uint64_t)(uint32_t)(700 + n) * 2654435761u) & 0xffffffffu);
    hash ^= hash >> 15;
    return ((ids[s] / 16) ^ (ids[s] >> firstShift[k])) + hash;
}
static uint32_t secondOf(int k, int s, int n) { uint32_t key = ids[s] + 700 + (uint32_t)n; return key + (key >> secondShift[k]); }
static void enter(int k, int s, int n, Answer answer)
{
    Place *p = &first[k][firstOf(k, s, n) % firstSize[k]];
    if (p->generation == generation)
        second[k][secondOf(k, p->s, p->n) % secondSize[k]] = *p;
    *p = (Place){ generation, s, n };
    truth[k][s][n] = (Truth){ generation, identity[n], answer };
}
static bool has(const Place *p, int s, int n) { return p->generation == generation && p->s == s && p->n == n; }
static void look(int k, int s, int n)
{
    const JSAtom uid = firstName + (JSAtom)n;
    const Truth *t = &truth[k][s][n];
    bool inFirst = has(&first[k][firstOf(k, s, n) % firstSize[k]], s, n), inSecond = has(&second[k][secondOf(k, s, n) % secondSize[k]], s, n);
    Answer is = { 0 };
    const void *e = NULL;
    if (k == 0 || k == 3) {
        const MegamorphicLoadEntry *l = k ? MegamorphicCache_findGetter(slot, ids[s], uid) : MegamorphicCache_findLoad(slot, ids[s], uid);
        if ((e = l))
            is = (Answer){ .encoded = l->encodedOffset, .holder = l->holder };
    } else if (k == 1) {
        const MegamorphicStoreEntry *l = MegamorphicCache_findStore(slot, ids[s], uid);
        if ((e = l))
            is = (Answer){ .a = l->newStructureID, .b = l->reallocating, .encoded = l->encodedOffset };
    } else {
        const MegamorphicHasEntry *l = MegamorphicCache_findHas(slot, ids[s], uid);
        if ((e = l))
            is = (Answer){ .a = l->result };
    }
    CHECK(!e == !(inFirst || inSecond));
    if (!e)
        return;
    CHECK(t->generation == generation && t->identity == identity[n]);
    CHECK(is.a == t->answer.a && is.b == t->answer.b && is.encoded == t->answer.encoded && is.holder == t->answer.holder);
    ++found, foundInSecond += !inFirst;
}
static void countNames(void)
{
    int is[names] = { 0 };
#define COUNT(table) \
    for (size_t i = 0; slot && i < sizeof slot->table / sizeof slot->table[0]; ++i) \
        if (slot->table[i].uid) \
            ++is[slot->table[i].uid - firstName];
    COUNT(loadCachePrimaryEntries) COUNT(loadCacheSecondaryEntries) COUNT(storeCachePrimaryEntries) COUNT(storeCacheSecondaryEntries) COUNT(hasCachePrimaryEntries) COUNT(hasCacheSecondaryEntries)
    COUNT(getterCachePrimaryEntries) COUNT(getterCacheSecondaryEntries)
    for (int i = 0; i < names; ++i)
        CHECK(counts[i] == is[i] + isAlive[i]);
}
static void newEpoch(void) { ++generation, epoch = epoch == 65535 ? (++wraps, 1) : (uint16_t)(epoch + 1); }

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    state = strtoull(argv[1], NULL, 0) * 0x9e3779b97f4a7c15u + 77;
    const uint64_t steps = strtoull(argv[2], NULL, 0);
    static JSObject holders[3] = { { .cell.type = ObjectType }, { .cell.type = JSFunctionType }, { .cell.type = DerivedStringObjectType } };
    const uint32_t start = 16 * (1 + rnd(1 << 20));
    for (int i = 0; i < structures; ++i)
        ids[i] = start + (uint32_t)(i < 50 ? i * 16 : (i - 49) * 32768 + (i & 3) * 16);
    for (int i = 0; i < names; ++i)
        counts[i] = 1, isAlive[i] = true, identity[i] = i;
    int identities = names;
    CHECK(MegamorphicCache_encodeOffset(0) == 2 && MegamorphicCache_encodeOffset(63) == 65 && MegamorphicCache_encodeOffset(64) == -2 && MegamorphicCache_encodeOffset(32830) == -32768 && MegamorphicCache_maxOffset == 32830);
    MegamorphicCache_registerWithHeap();
    endPass(vm, CollectionScope_Full);
    VM_invalidateStructureChainIntegrity(vm);
    CHECK(!slot);
    MegamorphicCache *cache = VM_ensureMegamorphicCache(vm);
    CHECK(cache && cache == slot && VM_ensureMegamorphicCache(vm) == cache && cache->epoch == 1);
    for (int i = 0; i < 2; ++i) {
        PropertyOffset offset = i ? MegamorphicCache_maxOffset + 1 : invalidOffset;
        MegamorphicCache_initAsHit(vm, slot, ids[0], firstName, &holders[0].cell, offset, true);
        MegamorphicCache_initAsGetterHit(vm, slot, ids[0], firstName, &holders[0].cell, offset, true);
        MegamorphicCache_initAsTransition(vm, slot, ids[0], ids[1], firstName, offset, false);
        MegamorphicCache_initAsReplace(vm, slot, ids[1], firstName, offset);
        CHECK(!MegamorphicCache_findLoad(slot, ids[0], firstName));
        CHECK(!MegamorphicCache_findGetter(slot, ids[0], firstName));
        CHECK(!MegamorphicCache_findStore(slot, ids[0], firstName));
        CHECK(!MegamorphicCache_findStore(slot, ids[1], firstName));
        CHECK(counts[0] == 1);
    }
    for (step = 0; step < steps; ++step) {
        const int k = (int)rnd(kinds), s = (int)rnd(structures), n = (int)rnd(names);
        const uint32_t what = rnd(1000);
        if (what < 480 && isAlive[n]) {
            static const PropertyOffset offsets[] = { 0, 5, 63, 64, 65, 1000, 32830 };
            const PropertyOffset offset = offsets[rnd(7)];
            const int32_t encoded = offset < 64 ? offset + 2 : 62 - offset;
            JSObject *holder = &holders[rnd(k == 3 ? 2 : 3)];
            const bool own = rnd(2), yes = rnd(2);
            const void *expected = own && holder != &holders[2] ? (void *)1 : holder;
            const uint32_t to = ids[rnd(structures)];
            const JSAtom uid = firstName + (JSAtom)n;
            if (k == 0 && rnd(3) == 0)
                enter(k, s, n, (Answer){ 0 }), MegamorphicCache_initAsMiss(vm, slot, ids[s], uid);
            else if (k == 0)
                enter(k, s, n, (Answer){ .encoded = encoded, .holder = expected }), MegamorphicCache_initAsHit(vm, slot, ids[s], uid, &holder->cell, offset, own);
            else if (k == 3)
                enter(k, s, n, (Answer){ .encoded = encoded, .holder = expected }), MegamorphicCache_initAsGetterHit(vm, slot, ids[s], uid, &holder->cell, offset, own);
            else if (k == 1 && yes)
                enter(k, s, n, (Answer){ .a = to, .b = own, .encoded = encoded }), MegamorphicCache_initAsTransition(vm, slot, ids[s], to, uid, offset, own);
            else if (k == 1)
                enter(k, s, n, (Answer){ .a = ids[s], .encoded = encoded }), MegamorphicCache_initAsReplace(vm, slot, ids[s], uid, offset);
            else
                enter(k, s, n, (Answer){ .a = yes }), (yes ? MegamorphicCache_initAsHasHit : MegamorphicCache_initAsHasMiss)(vm, slot, ids[s], uid);
            look(k, s, n);
        } else if (what < 990) {
            look(k, s, n);
        } else if (what < 994) {
            if (isAlive[n])
                isAlive[n] = false, --counts[n];
        } else if (what < 996 && rnd(12) == 0) {
            VM_invalidateStructureChainIntegrity(vm), newEpoch();
        } else if (what < 997 && rnd(12) == 0) {
            const bool full = rnd(3) == 0;
            endPass(vm, full ? CollectionScope_Full : CollectionScope_Eden), newEpoch(), ++collections;
            for (int i = 0; full && i < names; ++i)
                CHECK(counts[i] == isAlive[i]);
        } else if (what < 998 && rnd(60) == 0) {
            const bool byAge = rnd(2);
            aged += byAge;
            while (epoch != 65535)
                MegamorphicCache_bumpEpoch(vm, slot), newEpoch();
            countNames();
            if (byAge)
                endPass(vm, CollectionScope_Eden);
            else
                MegamorphicCache_bumpEpoch(vm, slot);
            newEpoch();
            CHECK(slot->epoch == 1);
            for (int i = 0; i < names; ++i)
                CHECK(counts[i] == isAlive[i]);
        }
        CHECK(slot->epoch == epoch);
        if (!isAlive[n] && !counts[n])
            counts[n] = 1, isAlive[n] = true, identity[n] = identities++, ++reused;
        if (step % 500 == 0)
            countNames();
    }
    countNames();
    MegamorphicCache_destroy(vm, slot), slot = NULL;
    countNames();
    printf("same: %llu checks, found %llu, in the second place %llu, numbers given out again %llu, collections %llu, epochs that began again %llu (%llu by a collection)\n", (unsigned long long)checks,
        (unsigned long long)found, (unsigned long long)foundInSecond, (unsigned long long)reused, (unsigned long long)collections, (unsigned long long)wraps, (unsigned long long)aged);
}
