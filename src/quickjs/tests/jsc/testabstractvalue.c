/// The abstract values: what is proved of a value. The judge knows no lattice: it goes through every pair of a value and a structure and asks whether the abstract value lets it through, now and behind the next
/// invalidation point. Limits and texts are typed after DFGStructureAbstractValue.h, DFGAbstractValue.cpp and TinyPtrSet.h of JavaScriptCore.
#include "abstract_world.h"
#include <math.h>

typedef struct Thing { JSValue value; int structure; SpeculatedType kind; } Thing;
static _Alignas(16) struct { JSString s; char room[16]; } cells[STRUCTURES];
static StringImpl letters = { .refCount = 2, .hashAndFlags = 0x14 };
enum { THINGS = STRUCTURES * 2 + 9 };
static Thing things[THINGS];
static uint64_t bitsOf(double d) { uint64_t w; memcpy(&w, &d, 8); return w + (UINT64_C(1) << 49); }
/// Of each structure one cell has it, and another cell of the same kind has it for now.
static void fillThings(void)
{
    static const SpeculatedType kinds[STRUCTURES] = { B(0), B(0), B(0), B(0), B(1), B(1), B(1), B(1), B(1), B(1), B(1), B(1), B(1), B(1), B(30), B(31), B(4), B(4), B(16), B(31), B(31), B(2), B(32), B(35) };
    int n = 0;
    for (int i = 0; i < STRUCTURES; i++) {
        cells[i].s.cell.type = structureRows[i].type;
        cells[i].s.fiber = (uintptr_t)&letters;
        things[n++] = (Thing){ (uintptr_t)&cells[i], i, kinds[i] };
        int other = i;
        while (kinds[other = (other + 1) % STRUCTURES] != kinds[i]) { }
        things[n++] = (Thing){ (uintptr_t)&cells[i], other, kinds[i] };
    }
    const Thing rest[] = { { 0, -1, B(47) }, { UINT64_C(0xfffe000000000001), -1, B(37) }, { UINT64_C(0xfffe000000000007), -1, B(38) }, { bitsOf(3), -1, B(41) }, { bitsOf(0.5), -1, B(42) }, { bitsOf(NAN), -1, B(43) },
        { 7, -1, B(45) }, { 2, -1, B(46) }, { 10, -1, B(46) } };
    memcpy(things + n, rest, sizeof rest);
}
static bool allowsStructure(const DFGAbstractValue *v, int i, bool later)
{
    uintptr_t word = v->structure.word;
    if (word == 4 || (!later && (word & 2)))
        return true;
    const DFGStructureList *list = (const DFGStructureList *)(word & ~(uintptr_t)3);
    if (!(word & 1))
        return list == (const void *)S(i);
    for (uint32_t k = 0; k < list->length; k++) {
        if (list->list[k] == S(i))
            return true;
    }
    return false;
}
static bool allows(const DFGAbstractValue *v, const Thing *t, bool later)
{
    if (!(v->type & t->kind) || (v->value && v->value != t->value))
        return false;
    return t->structure < 0 || (allowsStructure(v, t->structure, later) && (v->arrayModes & arrayModesFromStructure(S(t->structure))));
}

typedef struct Random { uint64_t seed; } Random;
static uint32_t next(Random *r, uint32_t below)
{
    r->seed ^= r->seed << 13, r->seed ^= r->seed >> 7, r->seed ^= r->seed << 17;
    return (uint32_t)(r->seed >> 24) % below;
}
static StructureSet randomSet(Random *r, uint32_t most, Structure **room)
{
    uint32_t size = 1 + next(r, most), n = 0;
    while (n < size) {
        Structure *s = S(next(r, STRUCTURES));
        bool there = false;
        for (uint32_t i = 0; i < n; i++)
            there |= room[i] == s;
        if (!there)
            room[n++] = s;
    }
    return (StructureSet){ size, size, room };
}
static DFGFrozenValue frozen(const Thing *t) { return (DFGFrozenValue){ t->value, t->structure < 0 ? NULL : S(t->structure), false }; }
static SpeculatedType randomKinds(Random *r)
{
    static const SpeculatedType some[] = { SpecObject, SpecCell, SpecArray, SpecInt32Only, SpecBytecodeNumber, SpecHeapTop, SpecBytecodeTop, SpecMisc, SpecFinalObject, SpecString, SpecCellCheck, SpecOther, SpecEmpty };
    SpeculatedType kinds = 0;
    for (uint32_t n = 1 + next(r, 3); n--;)
        kinds |= next(r, 4) ? some[next(r, 13)] : things[next(r, THINGS)].kind;
    return kinds;
}
static DFGAbstractValue make(World *w, Random *r)
{
    DFGAbstractValue v = { .effectEpoch = 3 };
    Structure *room[STRUCTURES];
    switch (next(r, 7)) {
    case 0: {
        DFGFrozenValue f = frozen(&things[next(r, THINGS)]);
        DFGAbstractValue_setConstant(&v, &w->g, &f, next(r, 3) ? DFG_StructuresAreWatched : DFG_StructuresAreClobbered);
        break;
    }
    case 1: DFGAbstractValue_setStructure(&v, &w->g, S(next(r, STRUCTURES))); break;
    case 2: case 3: {
        StructureSet set = randomSet(r, 6, room);
        DFGAbstractValue_setStructures(&v, &w->g, &set);
        break;
    }
    case 4: DFGAbstractValue_setType(&v, &w->g, randomKinds(r)); break;
    case 5: DFGAbstractValue_makeBytecodeTop(&v); break;
    case 6: break;
    }
    if (!next(r, 3))
        DFGAbstractValue_mergeType(&v, SpecOther);
    if (!next(r, 4))
        DFGAbstractValue_clobberStructures(&v, &w->g);
    return v;
}
static bool same(const DFGAbstractValue *a, const DFGAbstractValue *b)
{
    bool same = a->type == b->type && a->arrayModes == b->arrayModes && a->value == b->value && (a->structure.word & 6) == (b->structure.word & 6);
    for (int i = 0; i < STRUCTURES; i++)
        same &= allowsStructure(a, i, true) == allowsStructure(b, i, true);
    CHECK(same == DFGAbstractValue_equals(a, b));
    return same;
}

static void merging(void *seed, void *y)
{
    World w;
    begin(&w);
    Random r = { 88172645463325252u + (uintptr_t)seed * 7919 };
    for (int round = 0; round < 20000; round++) {
        DFGAbstractValue a = make(&w, &r), b = make(&w, &r), c = make(&w, &r), ab = a, ba = b, abc, bc = b, a_bc = a;
        const DFGAbstractValue a0 = a, b0 = b;
        bool changed = DFGAbstractValue_merge(&ab, &w.g, &b);
        CHECK(changed == !same(&ab, &a));
        CHECK(same(&a, &a0) && same(&b, &b0));
        DFGAbstractValue_merge(&ba, &w.g, &a);
        CHECK(same(&ab, &ba));
        abc = ab;
        DFGAbstractValue_merge(&abc, &w.g, &c);
        DFGAbstractValue_merge(&bc, &w.g, &c);
        DFGAbstractValue_merge(&a_bc, &w.g, &bc);
        CHECK(same(&abc, &a_bc));
        CHECK(!DFGAbstractValue_merge(&ab, &w.g, &a) && !DFGAbstractValue_merge(&ab, &w.g, &b) && !DFGAbstractValue_merge(&ab, &w.g, &ab));
        for (int i = 0; i < THINGS; i++) {
            for (int later = 0; later < 2; later++)
                CHECK(!(allows(&a, &things[i], later) || allows(&b, &things[i], later)) || allows(&ab, &things[i], later));
        }
        if (round % 1000 == 999) {
            end(&w);
            begin(&w);
        }
    }
    end(&w);
}

/// The structures themselves, not where they lie: a copy of a value shares its list.
static uint32_t structuresIn(const DFGAbstractValue *v)
{
    uint32_t result = 0;
    for (int i = 0; i < STRUCTURES; i++)
        result |= allowsStructure(v, i, true) ? 1u << i : 0;
    return result;
}
static bool nothing(const DFGAbstractValue *v) { return !v->type && !v->structure.word && !v->arrayModes && !v->value; }
/// Three rules of JavaScriptCore that this judge has to know. filterByValue takes the new value although another one was proved. A clobbered set that is smaller by three takes the place of one that holds now. Two clobbered sets with nothing in common are
/// nothing, although each stands for every structure until the invalidation point: nobody gets past that.
static void filtering(void *seed, void *y)
{
    World w;
    begin(&w);
    Random r = { 362436069362436069u + (uintptr_t)seed * 104729 };
    for (int round = 0; round < 40000; round++) {
        DFGAbstractValue a = make(&w, &r), b = make(&w, &r), f = a;
        const DFGAbstractValue a0 = a, b0 = b;
        const uint32_t inA = structuresIn(&a), inB = structuresIn(&b);
        DFGFiltrationResult result;
        Structure *room[STRUCTURES];
        StructureSet set = randomSet(&r, 12, room);
        SpeculatedType kinds = randomKinds(&r), admitted = next(&r, 2) ? SpecOther | SpecEmpty : 0;
        const Thing *t = &things[next(&r, THINGS)];
        DFGFrozenValue constant = frozen(t);
        ArrayModes modes = next(&r, 2) ? ALL_ARRAY_ARRAY_MODES : arrayModesFromStructure(S(next(&r, STRUCTURES)));
        int how = (int)next(&r, 6);
        switch (how) {
        case 0: result = DFGAbstractValue_filter(&f, &w.g, &b); break;
        case 1: result = DFGAbstractValue_filterType(&f, &w.g, kinds); break;
        case 2: result = DFGAbstractValue_filterStructures(&f, &w.g, &set, admitted); break;
        case 3: result = DFGAbstractValue_filterArrayModes(&f, &w.g, modes, admitted); break;
        case 4: result = DFGAbstractValue_filterByValue(&f, &w.g, &constant); break;
        default: result = DFGAbstractValue_filterClassInfo(&f, &w.g, &arrayClass); break;
        }
        CHECK(same(&a, &a0) && same(&b, &b0) && structuresIn(&a) == inA && structuresIn(&b) == inB);
        DFGAbstractValue_checkConsistency(&f);
        CHECK((result == DFG_Contradiction) == (nothing(&f) && (how == 0 || a.type)));
        uint32_t common = 0;
        for (int i = 0; i < STRUCTURES; i++)
            common += allowsStructure(&a, i, true) && allowsStructure(&b, i, true);
        bool grows = how == 0 && !(a.structure.word & 6) && (b.structure.word & 2) && DFGStructureAbstractValue_size(&a.structure) > DFGStructureAbstractValue_size(&b.structure) + 2;
        grows |= how == 4 && a.value && a.value != t->value;
        bool endsAtInvalidation = how == 0 && (a.structure.word & 2) && (b.structure.word & 2) && !common;
        CHECK(!f.type == nothing(&f) && !(f.type & ~a.type));
        for (int i = 0; i < THINGS; i++) {
            const Thing *e = &things[i];
            bool passes = how == 0 ? allows(&b, e, false) : how == 1 ? (kinds & e->kind) != 0 : how == 4 ? e->value == t->value
                : e->structure < 0 ? how != 5 && (admitted & e->kind)
                : how == 2 ? StructureSet_contains(&set, S(e->structure)) : how == 3 ? (modes & arrayModesFromStructure(S(e->structure))) != 0
                : structureRows[e->structure].classInfo == &arrayClass;
            CHECK(grows || !allows(&f, e, false) || allows(&a, e, false));
            CHECK(endsAtInvalidation || !(allows(&a, e, false) && passes) || allows(&f, e, false));
            CHECK(how || !(grows || endsAtInvalidation) || !allows(&f, e, true) || allows(&b, e, true) || allows(&a, e, true));
            CHECK(!(allows(&a, e, true) && (how ? passes : allows(&b, e, true))) || allows(&f, e, true));
            if (how == 1)
                CHECK(!allows(&f, e, false) || passes);
        }
        if (how == 0)
            CHECK(nothing(&f) || DFGAbstractValue_filter(&f, &w.g, &b) == DFG_FiltrationOK);
        if (round % 1000 == 999) {
            end(&w);
            begin(&w);
        }
    }
    end(&w);
}

/// The lazy way over the epochs gives what each effect does by itself. What lies in a set behind an effect is watched.
static void effects(void *seed, void *y)
{
    World w;
    begin(&w);
    Random r = { 521288629521288629u + (uintptr_t)seed * 15485863 };
    for (int round = 0; round < 40000; round++) {
        DFGAbstractValue lazy = make(&w, &r);
        lazy.effectEpoch = DFGAbstractValueClobberEpoch_first(DFG_StructuresAreWatched);
        CHECK_EQ(lazy.effectEpoch, 3);
        DFGStructureAbstractValue_observeInvalidationPoint(&lazy.structure);
        memset(w.watched, 0, sizeof w.watched);
        DFGAbstractValue eager = lazy, before = lazy;
        DFGAbstractValueClobberEpoch now = lazy.effectEpoch;
        for (uint32_t n = next(&r, 5); n--;) {
            if (next(&r, 2)) {
                DFGAbstractValueClobberEpoch_clobber(&now);
                DFGAbstractValue_clobberStructures(&eager, &w.g);
            } else {
                DFGAbstractValueClobberEpoch_observeInvalidationPoint(&now);
                DFGStructureAbstractValue_observeInvalidationPoint(&eager.structure);
            }
        }
        DFGAbstractValue_fastForwardTo(&lazy, &w.g, now);
        CHECK(same(&lazy, &eager) && lazy.effectEpoch == now);
        CHECK(DFGAbstractValueClobberEpoch_structureClobberState(now) == (now & 1 ? DFG_StructuresAreWatched : DFG_StructuresAreClobbered));
        for (int i = 0; i < THINGS; i++) {
            const Thing *e = &things[i];
            if (now > 3 && e->structure >= 0 && lazy.structure.word != 4 && allowsStructure(&lazy, e->structure, true))
                CHECK(w.watched[e->structure]);
            CHECK(!allows(&before, e, false) || (allows(&lazy, e, false) && allows(&lazy, e, true)));
            if (now > 3 && !(now & 1) && (before.type & e->kind) && (!before.value || before.value == e->value) && !DFGStructureAbstractValue_isClear(&before.structure))
                CHECK(allows(&lazy, e, false));
        }

        DFGAbstractValue moved = make(&w, &r), old = moved;
        DFGTransition list[3];
        uint32_t count = 1 + next(&r, 3);
        for (uint32_t i = 0; i < count; i++)
            list[i] = (DFGTransition){ S(next(&r, STRUCTURES)), S(next(&r, STRUCTURES)) };
        if (count == 1)
            DFGAbstractValue_observeTransition(&moved, &w.g, list[0].previous, list[0].next);
        else
            DFGAbstractValue_observeTransitions(&moved, &w.g, list, count);
        for (int i = 0; i < THINGS; i++) {
            const Thing *e = &things[i];
            CHECK(!allows(&old, e, false) || allows(&moved, e, false));
            for (uint32_t k = 0; k < count && e->structure >= 0 && old.value == 0; k++) {
                if (allows(&old, e, false) && list[k].previous == S(e->structure))
                    CHECK(allows(&moved, &(Thing){ e->value, (int)indexOf(list[k].next), e->kind }, false));
            }
        }
        if (round % 1000 == 999) {
            end(&w);
            begin(&w);
        }
    }
    end(&w);
}

static void sets(void *seed, void *y)
{
    World w;
    begin(&w);
    Random r = { 5783321578332157u + (uintptr_t)seed };
    for (int round = 0; round < 40000; round++) {
        Structure *room[STRUCTURES], *room2[STRUCTURES], *one;
        StructureSet a = randomSet(&r, 5, room), b = randomSet(&r, 5, room2);
        DFGStructureAbstractValue x = DFGStructureAbstractValue_fromSet(&w.g, &a), z = DFGStructureAbstractValue_fromSet(&w.g, &b);
        uint32_t common = 0;
        for (uint32_t i = 0; i < a.size; i++)
            common += StructureSet_contains(&b, a.list[i]);
        StructureSet back = DFGStructureAbstractValue_set(&x, &one);
        CHECK(back.size == a.size && DFGStructureAbstractValue_size(&x) == a.size);
        for (uint32_t i = 0; i < a.size; i++)
            CHECK(back.list[i] == a.list[i] && DFGStructureAbstractValue_at(&x, i) == a.list[i]);
        CHECK(DFGStructureAbstractValue_onlyStructure(&x) == (a.size == 1 ? a.list[0] : NULL));
        CHECK(DFGStructureAbstractValue_isSubsetOf(&x, &z) == (common == a.size) && DFGStructureAbstractValue_isSubsetOfSet(&x, &b) == (common == a.size));
        CHECK(DFGStructureAbstractValue_isSupersetOf(&x, &z) == (common == b.size) && DFGStructureAbstractValue_isSupersetOfSet(&x, &b) == (common == b.size));
        CHECK(DFGStructureAbstractValue_overlaps(&x, &z) == (common > 0) && DFGStructureAbstractValue_overlapsSet(&x, &b) == (common > 0));
        CHECK(DFGStructureAbstractValue_equals(&x, &z) == (common == a.size && common == b.size));
        DFGStructureAbstractValue dirty = { x.word | 2 }, dirty2 = { z.word | 2 }, all = { 4 };
        CHECK(!DFGStructureAbstractValue_isSubsetOf(&dirty, &z) && DFGStructureAbstractValue_isSubsetOf(&x, &dirty2) == (common == a.size) && DFGStructureAbstractValue_isSubsetOf(&dirty, &dirty2) == (common == a.size));
        CHECK(DFGStructureAbstractValue_overlaps(&dirty, &z) && DFGStructureAbstractValue_overlaps(&x, &dirty2) && DFGStructureAbstractValue_overlaps(&x, &all));
        CHECK(DFGStructureAbstractValue_isSubsetOf(&x, &all) && !DFGStructureAbstractValue_isSubsetOf(&all, &x) && !DFGStructureAbstractValue_isSubsetOf(&all, &all));
        CHECK(!DFGStructureAbstractValue_equals(&dirty, &x) && !DFGStructureAbstractValue_onlyStructure(&dirty) && DFGStructureAbstractValue_contains(&dirty, S(0)));
        if (round % 1000 == 999) {
            end(&w);
            begin(&w);
        }
    }
    end(&w);
}

typedef struct Text { char bytes[4096]; size_t length; } Text;
static void writeText(void *t, const char *bytes, size_t length)
{
    Text *text = t;
    memcpy(text->bytes + text->length, bytes, length);
    text->bytes[text->length += length] = 0;
}
static void looks(const DFGAbstractValue *v, const char *expected)
{
    Text text = { .length = 0 };
    PrintStream out = { &text, writeText };
    DFGAbstractValue_dump(v, &out);
    if (strcmp(text.bytes, expected))
        fprintf(stderr, "%s, expected %s\n", text.bytes, expected);
    CHECK(!strcmp(text.bytes, expected));
}
static void byHand(void *x, void *y)
{
    World w;
    begin(&w);
    DFGStructureAbstractValue s = DFG_NO_STRUCTURES, big, small;
    for (uint32_t i = 2; i < 12; i++)
        CHECK(DFGStructureAbstractValue_add(&s, &w.g, S(i)) && DFGStructureAbstractValue_size(&s) == i - 1);
    CHECK(!DFGStructureAbstractValue_add(&s, &w.g, S(4)) && !DFGStructureAbstractValue_isTop(&s));
    big = s;
    CHECK(DFGStructureAbstractValue_add(&s, &w.g, S(12)) && DFGStructureAbstractValue_isTop(&s));

    small = DFGStructureAbstractValue_of(S(2));
    DFGStructureAbstractValue_clobber(&small, &w.g);
    CHECK(DFGStructureAbstractValue_isClobbered(&small) && w.watched[2] && !w.watched[3]);
    Structure *four[] = { S(3), S(4), S(5), S(6) };
    DFGStructureAbstractValue kept = small, taken = small;
    DFGStructureAbstractValue_filterSet(&kept, &w.g, &(StructureSet){ 4, 4, four });
    CHECK(kept.word == small.word);
    DFGStructureAbstractValue_filterSet(&taken, &w.g, &(StructureSet){ 3, 3, four });
    CHECK(!DFGStructureAbstractValue_isClobbered(&taken) && DFGStructureAbstractValue_size(&taken) == 3);
    DFGStructureAbstractValue three = DFGStructureAbstractValue_fromSet(&w.g, &(StructureSet){ 3, 3, four }), more = DFGStructureAbstractValue_fromSet(&w.g, &(StructureSet){ 4, 4, four }), three0 = three;
    DFGStructureAbstractValue_filter(&three, &w.g, &small);
    CHECK(three.word == three0.word);
    DFGStructureAbstractValue_filter(&more, &w.g, &small);
    CHECK(more.word == small.word);
    DFGStructureAbstractValue bad = DFGStructureAbstractValue_of(S(1)), mixed = DFGStructureAbstractValue_fromSet(&w.g, &(StructureSet){ 2, 2, (Structure *[]){ S(7), S(13) } });
    DFGStructureAbstractValue_clobber(&bad, &w.g);
    DFGStructureAbstractValue_clobber(&mixed, &w.g);
    CHECK(bad.word == 4 && mixed.word == 4 && !w.watched[1] && !w.watched[7]);

    DFGStructureAbstractValue order = DFGStructureAbstractValue_fromSet(&w.g, &(StructureSet){ 4, 4, (Structure *[]){ S(0), S(5), S(6), S(3) } });
    DFGStructureAbstractValue_filterType(&order, &w.g, SpecFinalObject);
    CHECK(DFGStructureAbstractValue_size(&order) == 2 && DFGStructureAbstractValue_at(&order, 0) == S(0) && DFGStructureAbstractValue_at(&order, 1) == S(3));
    CHECK(!DFGStructureAbstractValue_isSubClassOf(&big, &arrayClass) && !DFGStructureAbstractValue_isNotSubClassOf(&big, &arrayClass));
    DFGStructureAbstractValue_filterClassInfo(&big, &w.g, &arrayClass);
    CHECK(DFGStructureAbstractValue_size(&big) == 8 && DFGStructureAbstractValue_isSubClassOf(&big, &arrayClass) && DFGStructureAbstractValue_isSubClassOf(&big, &objectClass));
    CHECK(DFGStructureAbstractValue_isNotSubClassOf(&order, &arrayClass));

    CHECK_EQ(speculationFromClassInfoInheritance(&arrayClass), B(1) | B(30));
    CHECK_EQ(speculationFromClassInfoInheritance(&textClass), B(32) | B(33) | B(34));
    CHECK_EQ(speculationFromClassInfoInheritance(&resizableViewClass), B(4));
    CHECK_EQ(speculationFromClassInfoInheritance(&objectClass), SpecCell);

    DFGAbstractValue v = { .effectEpoch = 3 };
    looks(&v, "(None, 1:StructuresAreWatched)");
    DFGAbstractValue_makeFullTop(&v);
    looks(&v, "(FullTop, TOP, TOP, 1:StructuresAreWatched)");
    CHECK(DFGAbstractValue_isBytecodeTop(&v) && DFGAbstractValue_isHeapTop(&v) && !DFGAbstractValue_hasClobberableState(&v) && DFGAbstractValue_valueIsTop(&v));
    DFGAbstractValue_makeHeapTop(&v);
    CHECK(!DFGAbstractValue_isBytecodeTop(&v) && DFGAbstractValue_isHeapTop(&v));
    DFGAbstractValue_setStructure(&v, &w.g, S(10));
    CHECK(DFGAbstractValue_hasClobberableState(&v) && DFGAbstractValue_contains(&v, S(10)) && !DFGAbstractValue_contains(&v, S(5)));
    v.effectEpoch = 6;
    char expected[200];
    snprintf(expected, sizeof expected, "(Array, CopyOnWriteArrayWithInt32, [0x%llx], 3:StructuresAreClobbered)", (unsigned long long)(uintptr_t)S(10));
    looks(&v, expected);
    CHECK(DFGAbstractValue_changeStructure(&v, &w.g, &(StructureSet){ 1, 1, (Structure *[]){ S(5) } }) == DFG_FiltrationOK && DFGAbstractValue_contains(&v, S(5)) && v.arrayModes == 1u << 5);
    CHECK(DFGAbstractValue_changeStructure(&v, &w.g, &(StructureSet){ 1, 1, (Structure *[]){ S(0) } }) == DFG_Contradiction && nothing(&v));
    CHECK(DFGAbstractValue_changeStructure(&v, &w.g, &(StructureSet){ 1, 1, (Structure *[]){ S(5) } }) == DFG_FiltrationOK && nothing(&v));
    v.effectEpoch = 3;
    CHECK(DFGAbstractValue_fastForwardToAndFilterUnproven(&v, &w.g, 6, SpecArray) == DFG_FiltrationOK && nothing(&v) && v.effectEpoch == 6);
    DFGAbstractValue_setStructure(&v, &w.g, S(5));
    v.effectEpoch = 3;
    CHECK(DFGAbstractValue_fastForwardToAndFilterUnproven(&v, &w.g, 6, SpecArray) == DFG_FiltrationOK && v.effectEpoch == 6 && DFGStructureAbstractValue_isClobbered(&v.structure));
    CHECK(DFGAbstractValue_fastForwardToAndFilterUnproven(&v, &w.g, 7, SpecInt32Only) == DFG_Contradiction && nothing(&v) && v.effectEpoch == 7);
    DFGAbstractValue_setType(&v, &w.g, SpecStringIdent | SpecOther);
    CHECK(DFGStructureAbstractValue_onlyStructure(&v.structure) == S(22) && v.arrayModes == ALL_ARRAY_MODES);
    DFGAbstractValue_setType(&v, &w.g, SpecSymbol);
    CHECK(DFGStructureAbstractValue_onlyStructure(&v.structure) == S(23));
    DFGAbstractValue_setType(&v, &w.g, SpecSymbol | SpecString);
    CHECK(DFGStructureAbstractValue_isTop(&v.structure));
    CHECK(DFGStructureClobberState_merge(DFG_StructuresAreWatched, DFG_StructuresAreClobbered) == DFG_StructuresAreClobbered && DFGStructureClobberState_merge(DFG_StructuresAreWatched, DFG_StructuresAreWatched) == DFG_StructuresAreWatched);

    DFGFrozenValue number = { UINT64_C(0xfffe000000000007), NULL, false };
    DFGAbstractValue_setConstant(&v, &w.g, &number, DFG_StructuresAreWatched);
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultDouble, NULL);
    CHECK(v.type == B(41) && v.value == bitsOf(7));
    DFGAbstractValue_setConstant(&v, &w.g, &number, DFG_StructuresAreWatched);
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultInt52, NULL);
    CHECK(v.type == B(39) && v.value == number.value);
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultJS, NULL);
    CHECK_EQ(v.type, B(37) | B(38));
    DFGFrozenValue doubleInt = { bitsOf(7), NULL, false };
    DFGAbstractValue_setConstant(&v, &w.g, &doubleInt, DFG_StructuresAreWatched);
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultInt52, NULL);
    CHECK(v.type == B(39));
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultJS, NULL);
    CHECK(v.type == (B(37) | B(38)) && v.value == number.value && validateSpeculation(v.type, v.value));
    DFGFrozenValue largeInt52 = { bitsOf(4294967296.0), NULL, false };
    DFGAbstractValue_setConstant(&v, &w.g, &largeInt52, DFG_StructuresAreWatched);
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultInt52, NULL);
    CHECK(v.type == B(40));
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultJS, NULL);
    CHECK(v.type == B(41) && v.value == largeInt52.value && validateSpeculation(v.type, v.value));
    DFGAbstractValue_setNonCellType(&v, B(37) | B(42));
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultInt52, NULL);
    CHECK_EQ(v.type, B(39) | B(40));
    DFGAbstractValue_fixTypeForRepresentation(&v, &w.g, NodeResultJS, NULL);
    CHECK_EQ(v.type, B(37) | B(38) | B(41));
    end(&w);
}

static void entries(void *x, void *y)
{
    World w;
    begin(&w);
    DFGAbstractValue v = { .effectEpoch = 3 };
    const JSValue seven = UINT64_C(0xfffe000000000007), list = (uintptr_t)&cells[5];
    format = FlushedInt32;
    CHECK(!DFGAbstractValue_mergeOSREntryValue(&v, &w.g, bitsOf(0.5), NULL, NULL) && nothing(&v));
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, seven, NULL, NULL) && v.value == seven && v.type == (B(37) | B(38)) - B(37));
    CHECK(!DFGAbstractValue_mergeOSREntryValue(&v, &w.g, seven, NULL, NULL));
    CHECK(DFGAbstractValue_validateOSREntryValue(&v, seven, FlushedInt32) && !DFGAbstractValue_validateOSREntryValue(&v, seven + 1, FlushedInt32));
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, UINT64_C(0xfffe000000000001), NULL, NULL) && !v.value && v.type == (B(37) | B(38)));
    CHECK(DFGAbstractValue_validateOSREntryValue(&v, seven + 1, FlushedInt32) && !DFGAbstractValue_validateOSREntryValue(&v, bitsOf(0.5), FlushedJSValue) && !DFGAbstractValue_validateOSREntryValue(&v, 0, FlushedJSValue));

    DFGAbstractValue_clear(&v);
    format = FlushedDouble;
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, seven, NULL, NULL) && v.value == bitsOf(7) && v.type == B(41));
    CHECK(DFGAbstractValue_validateOSREntryValue(&v, seven, FlushedDouble) && DFGAbstractValue_validateOSREntryValue(&v, bitsOf(7), FlushedDouble) && !DFGAbstractValue_validateOSREntryValue(&v, seven + 1, FlushedDouble));
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, bitsOf(0.5), NULL, NULL) && !v.value && v.type == (B(41) | B(42)));
    CHECK(DFGAbstractValue_validateOSREntryValue(&v, seven, FlushedDouble) && DFGAbstractValue_validateOSREntryValue(&v, bitsOf(0.5), FlushedDouble) && !DFGAbstractValue_validateOSREntryValue(&v, 0, FlushedDouble));
    DFGAbstractValue_clear(&v);
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, bitsOf(0.5), NULL, NULL) && v.type == B(42));
    CHECK(!DFGAbstractValue_validateOSREntryValue(&v, seven, FlushedDouble));

    DFGAbstractValue_clear(&v);
    format = FlushedInt52;
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, seven, NULL, NULL) && v.type == B(39));
    CHECK(DFGAbstractValue_validateOSREntryValue(&v, bitsOf(7), FlushedInt52) && DFGAbstractValue_validateOSREntryValue(&v, seven, FlushedInt52) && !DFGAbstractValue_validateOSREntryValue(&v, seven + 1, FlushedInt52));
    CHECK(!DFGAbstractValue_mergeOSREntryValue(&v, &w.g, bitsOf(0.5), NULL, NULL));

    DFGAbstractValue_clear(&v);
    format = FlushedCell;
    cells[5].s.cell.structureID = StructureID_encode(S(5));
    uintptr_t oldBase = structureIDBase;
    structureIDBase = (uintptr_t)S(5) & ~(uintptr_t)UINT32_MAX;
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, list, NULL, NULL) && v.value == list && v.type == B(1) && v.arrayModes == 1u << 5 && DFGStructureAbstractValue_onlyStructure(&v.structure) == S(5));
    CHECK(DFGAbstractValue_validateOSREntryValue(&v, list, FlushedCell));
    cells[5].s.cell.structureID = StructureID_encode(S(7));
    CHECK(!DFGAbstractValue_validateOSREntryValue(&v, list, FlushedCell));
    CHECK(DFGAbstractValue_mergeOSREntryValue(&v, &w.g, list, NULL, NULL) && v.value == list && v.arrayModes == (1u << 5 | 1u << 9) && DFGStructureAbstractValue_size(&v.structure) == 2);
    CHECK(DFGAbstractValue_validateOSREntryValue(&v, list, FlushedCell));
    structureIDBase = oldBase;
    end(&w);
}

static void addAll(void)
{
    World w;
    begin(&w);
    end(&w);
    fillThings();
    for (uintptr_t i = 0; i < 4; i++) {
        Test_add("merge", merging, (void *)i, NULL);
        Test_add("filter", filtering, (void *)i, NULL);
        Test_add("effects", effects, (void *)i, NULL);
        Test_add("sets", sets, (void *)i, NULL);
    }
    Test_add("by hand", byHand, NULL, NULL);
    Test_add("entries", entries, NULL, NULL);
}
int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
