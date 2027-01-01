/// The abstract values: modes of lists. The rows were typed after the cases of DFGArrayMode.cpp and DFGArrayMode.h of JavaScriptCore; the laws ask structures one by one.
#include "abstract_world.h"
#include "osr.h"

enum { NA = Array_NonArray, ONA = Array_OriginalNonArray, A = Array_IsArray, OA = Array_OriginalArray, ONC = Array_OriginalNonCopyOnWriteArray, OC = Array_OriginalCopyOnWriteArray, PA = Array_PossiblyArray };
enum { Sane = Array_InBoundsSaneChain, In = Array_InBounds, Hole = Array_ToHole, OutSane = Array_OutOfBoundsSaneChain, Out = Array_OutOfBounds, AsIs = Array_AsIs, Conv = Array_Convert, R = Array_Read, W = Array_Write };
#define M(n) (UINT32_C(1) << (n))
static void is(DFGArrayMode m, int type, int arrayClass, int speculation, int conversion, int action, int line)
{
    if (m.type == type && m.arrayClass == arrayClass && m.speculation == speculation && m.conversion == conversion && m.action == action)
        return;
    fprintf(stderr, "line %d: %d %d %d %d %d, expected %d %d %d %d %d\n", line, m.type, m.arrayClass, m.speculation, m.conversion, m.action, type, arrayClass, speculation, conversion, action);
    Test_fail(__FILE__, line, "the mode is another one");
}
#define IS(m, type, arrayClass, speculation, conversion, action) is((m), Array_##type, (arrayClass), (speculation), (conversion), (action), __LINE__)
static DFGArrayMode observe(ArrayModes modes, uint32_t flags, int action) { return DFGArrayMode_fromObserved(&(ArrayProfile){ .arrayProfileFlags = flags, .observedArrayModes = modes }, (DFGArrayAction)action, false); }
enum { StoreHole = 1, Outside = 2, Large = 4, Intercepts = 8, NotOriginal = 16, Resizable = 32, Frozen = 256 };

static void observed(void *x, void *y)
{
    IS(observe(0, 0, W), Unprofiled, NA, Sane, AsIs, R);
    IS(observe(M(0), 0, R), SelectUsingPredictions, ONA, In, AsIs, R);
    IS(observe(M(0), NotOriginal, R), SelectUsingPredictions, NA, In, AsIs, R);
    IS(observe(M(0), 0, W), SelectUsingArguments, ONA, Out, Conv, W);
    IS(observe(M(0), Intercepts | StoreHole, W), SelectUsingPredictions, ONA, Hole, AsIs, W);
    IS(observe(M(3), 0, R), Undecided, OA, In, AsIs, R);
    IS(observe(M(3), NotOriginal, R), Undecided, A, In, AsIs, R);
    IS(observe(M(3), Intercepts, W), SelectUsingArguments, A, Out, Conv, W);
    IS(observe(M(0) | M(3), 0, R), SelectUsingPredictions, NA, In, AsIs, R);
    IS(observe(M(0) | M(3), 0, W), SelectUsingArguments, PA, Out, Conv, W);
    IS(observe(M(0) | M(3), Intercepts, W), SelectUsingPredictions, NA, In, AsIs, W);
    IS(observe(M(5), 0, R), Int32, ONC, In, AsIs, R);
    IS(observe(M(5), NotOriginal, W), Int32, A, In, AsIs, W);
    IS(observe(M(21), 0, R), Int32, OC, In, AsIs, R);
    IS(observe(M(21), 0, W), Int32, OC, In, Conv, W);
    IS(observe(M(5) | M(21), 0, R), Int32, OA, In, AsIs, R);
    IS(observe(M(5) | M(21), StoreHole, W), Int32, OA, Hole, Conv, W);
    IS(observe(M(4), 0, R), Int32, ONA, In, AsIs, R);
    IS(observe(M(4) | M(5), 0, R), Int32, PA, In, AsIs, R);
    IS(observe(M(4) | M(21), 0, W), Int32, PA, In, Conv, W);
    IS(observe(M(7), 0, W), Double, ONC, In, AsIs, W);
    IS(observe(M(23), NotOriginal, W), Double, A, In, Conv, W);
    IS(observe(M(9) | M(25), 0, R), Contiguous, OA, In, AsIs, R);
    IS(observe(M(8), NotOriginal, R), Contiguous, NA, In, AsIs, R);
    IS(observe(M(10), 0, W), ArrayStorage, ONA, In, AsIs, W);
    IS(observe(M(11), 0, W), ArrayStorage, OA, In, AsIs, W);
    IS(observe(M(10) | M(11), 0, W), ArrayStorage, PA, In, AsIs, W);
    IS(observe(M(10) | M(12), 0, W), SlowPutArrayStorage, ONA, In, AsIs, W);
    IS(observe(M(13), 0, W), SlowPutArrayStorage, A, In, AsIs, W);
    IS(observe(M(12) | M(13), 0, W), SlowPutArrayStorage, PA, In, AsIs, W);
    IS(observe(M(10) | M(13), 0, W), SlowPutArrayStorage, PA, In, Conv, W);
    IS(observe(M(16), 0, R), Int8Array, ONA, In, AsIs, R);
    IS(observe(M(31), NotOriginal, W), BigUint64Array, NA, In, AsIs, W);
    IS(observe(M(22), 0, R), Float16Array, ONA, In, AsIs, R);
    IS(observe(M(16) | M(19), 0, R), Generic, ONA, In, AsIs, R);
    IS(observe(M(16) | M(5), 0, R), Generic, ONA, In, AsIs, R);
    IS(observe(M(0) | M(5), Intercepts, W), SelectUsingPredictions, NA, In, AsIs, R);
    IS(observe(M(0) | M(5), 0, R), Int32, PA, In, Conv, R);
    IS(observe(M(5) | M(7), 0, R), Double, ONC, In, Conv, R);
    IS(observe(M(3) | M(5), 0, W), Int32, ONC, In, Conv, W);
    IS(observe(M(5) | M(7) | M(9) | M(25), 0, W), Contiguous, OA, In, Conv, W);
    IS(observe(M(1), 0, R), SelectUsingArguments, A, In, Conv, R);
    IS(observe(M(4) | M(8), 0, R), Contiguous, ONA, In, Conv, R);
    IS(observe(M(21), Frozen, W), SlowPutArrayStorage, A, In, Conv, W);
    IS(observe(M(21), Frozen, R), Int32, OC, In, AsIs, R);
    DFGArrayMode m = DFGArrayMode_fromObserved(&(ArrayProfile){ .arrayProfileFlags = Large | Resizable | StoreHole, .observedArrayModes = M(16) }, Array_Read, true);
    IS(m, Int8Array, ONA, Out, AsIs, R);
    CHECK(m.mayBeLargeTypedArray && m.mayBeResizable && m.word == (14u | 1u << 8 | 4u << 16 | 0x60u << 24));
}

/// Whatever was seen, a check without conversion lets it through, unless the mode decides nothing or is Generic.
static void everyProfile(void *x, void *y)
{
    static const uint32_t flags[] = { 0, StoreHole, Intercepts, NotOriginal, Frozen, Intercepts | NotOriginal };
    static const uint8_t bits[] = { 0, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 21, 23, 25, 16, 31 };
    for (uint32_t subset = 1; subset < 1u << 18; subset++) {
        ArrayModes modes = 0;
        for (int i = 0; i < 18; i++)
            modes |= subset >> i & 1 ? M(bits[i]) : 0;
        for (int i = 0; i < 6; i++) {
            for (int action = R; action <= W; action++) {
                DFGArrayMode m = observe(modes, flags[i], action);
                if (m.conversion == Array_AsIs && DFGArrayMode_isSpecific(m))
                    CHECK(!(modes & ~DFGArrayMode_arrayModesThatPassFiltering(m)));
                CHECK(!DFGArrayMode_isJSArrayWithOriginalStructure(m) || (DFGArrayMode_benefitsFromOriginalArray(m) && !(flags[i] & NotOriginal)));
            }
        }
    }
}

bool DFGGraph_hasExitSite(DFGGraph *g, CodeOrigin at, uint8_t kind) { (void)at; return WORLD(g)->exits >> kind & 1; }
bool DFGGraph_isWatchingGlobalObjectWatchpoint(DFGGraph *g, JSGlobalObject *ctx, WatchpointSet *set)
{
    CHECK(ctx == (JSGlobalObject *)0x5000 && set == (WatchpointSet *)(void *)&realmSets.arrayPrototypeChainIsSaneWatchpointSet);
    return WORLD(g)->chainIsSane;
}
RealmWatchpointSets *JSGlobalObject_watchpoints(JSGlobalObject *ctx) { (void)ctx; return &realmSets; }
JSAtom CacheableIdentifier_uid(CacheableIdentifier i) { return (JSAtom)(i.bits >> 1); }
CacheableIdentifier DFGNode_cacheableIdentifier(const DFGNode *n) { return (CacheableIdentifier){ n->opInfo }; }
Structure *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t type)
{
    CHECK(ctx == (JSGlobalObject *)0x5000);
    for (int i = 4; i < 13; i++) {
        if (structureRows[i].mode == type)
            return S(i);
    }
    abort();
}
Structure *JSGlobalObject_typedArrayStructureConcurrently(JSGlobalObject *ctx, uint8_t type, bool resizable) { (void)ctx; return type == Int8ArrayType && !resizable ? S(16) : NULL; }
bool isResizableOrGrowableSharedTypedArrayIncludingDataView(const ClassInfo *c) { return c == &resizableViewClass; }

static DFGArrayMode mode(int type, int arrayClass, int speculation, int conversion, int action) { return DFGArrayMode_make((DFGArrayType)type, (DFGArrayClass)arrayClass, (DFGArraySpeculation)speculation, (DFGArrayConversion)conversion, (DFGArrayAction)action); }
static DFGArrayMode refine(World *w, DFGNodeType op, DFGArrayMode m, SpeculatedType base, SpeculatedType index, SpeculatedType value, uint64_t exits)
{
    DFGNode node = { .op = op };
    w->exits = exits;
    return DFGArrayMode_refine(m, &w->g, &node, base, index, value);
}
static void refining(void *x, void *y)
{
    World w;
    begin(&w);
    const uint64_t outside = B(ExitKind_OutOfBounds), hole = B(ExitKind_LoadFromHole), exotic = B(ExitKind_ExoticObjectMode), badType = B(ExitKind_BadType), resizable = B(ExitKind_UnexpectedResizableArrayBufferView);
    const SpeculatedType i = B(37), list = B(1);
    DFGArrayMode int32 = mode(Array_Int32, ONC, In, AsIs, W), predictions = mode(Array_SelectUsingPredictions, ONA, In, AsIs, R), arguments = mode(Array_SelectUsingArguments, A, Out, Conv, W);
    DFGArrayMode undecided = mode(Array_Undecided, OA, In, AsIs, R), view = mode(Array_Uint8Array, ONA, Hole, AsIs, R), unprofiled = { .word = Array_Unprofiled };
#define REFINE(op, m, base, index, value, exits) refine(&w, DFG_##op, (m), (base), (index), (value), (exits))
    IS(REFINE(PutByVal, int32, 0, i, i, 0), ForceExit, NA, In, AsIs, W);
    IS(REFINE(PutByVal, int32, list, 0, i, 0), ForceExit, NA, In, AsIs, W);
    IS(REFINE(PutByVal, int32, list, B(41), i, 0), Generic, NA, In, AsIs, W);
    IS(REFINE(PutByVal, int32, list, i | B(46), i, 0), Int32, ONC, In, AsIs, W);
    IS(REFINE(PutByVal, int32, list, i | B(46), i, badType), Generic, NA, In, AsIs, W);
    IS(REFINE(GetByVal, unprofiled, B(7), i | B(46), 0, 0), Generic, NA, In, AsIs, R);
    DFGArrayMode large = view;
    large.mayBeLargeTypedArray = 1;
    IS(REFINE(GetByVal, large, B(7), B(41), 0, 0), Uint8Array, ONA, Out, AsIs, R);
    IS(REFINE(GetByVal, view, B(7), i, 0, exotic), Generic, NA, In, AsIs, R);
    IS(REFINE(PutByVal, int32, list, i, i, exotic), Int32, ONC, In, AsIs, W);
    IS(REFINE(PutByVal, int32, list, i, i, hole), Int32, ONC, Out, AsIs, W);
    IS(REFINE(PutByVal, int32, list, i, B(41), 0), Double, ONC, In, Conv, W);
    IS(REFINE(PutByVal, int32, list, i, B(46), 0), Contiguous, ONC, In, Conv, W);
    IS(REFINE(PutByVal, int32, list, i, 0, 0), Int32, ONC, In, AsIs, W);
    IS(REFINE(PutByVal, mode(Array_Double, ONC, In, AsIs, W), list, i, i, 0), Double, ONC, In, AsIs, W);
    IS(REFINE(PutByVal, mode(Array_Double, ONC, In, AsIs, W), list, i, B(0), 0), Contiguous, ONC, In, Conv, W);
    IS(REFINE(PutByVal, arguments, list, i, 0, 0), ForceExit, A, Out, Conv, W);
    IS(REFINE(PutByVal, arguments, list, i, i, 0), Int32, A, Out, Conv, W);
    IS(REFINE(PutByVal, arguments, list, i, i | B(42), 0), Double, A, Out, Conv, W);
    IS(REFINE(PutByVal, arguments, list, i, B(32), 0), Contiguous, A, Out, Conv, W);
    w.chainIsSane = true;
    IS(REFINE(GetByVal, undecided, list, i, 0, 0), Undecided, OA, Sane, AsIs, R);
    IS(REFINE(GetByVal, undecided, list, i, 0, outside), Generic, NA, In, AsIs, R);
    IS(REFINE(GetArrayLength, undecided, list, i, 0, outside), Undecided, OA, In, AsIs, R);
    IS(REFINE(GetByVal, DFGArrayMode_withArrayClass(undecided, A), list, i, 0, 0), Generic, NA, In, AsIs, R);
    w.chainIsSane = false;
    IS(REFINE(GetByVal, undecided, list, i, 0, 0), Generic, NA, In, AsIs, R);
    DFGNode byName = { .op = DFG_GetById, .opInfo = 50 << 1 };
    enum { JS_NULL_ATOM,
#define DEF(name, letters) A_##name,
#include "engine/quickjs-atom.h"
#undef DEF
    };
    w.exits = 0;
    byName.opInfo = (uint64_t)A_length << 1;
    IS(DFGArrayMode_refine(undecided, &w.g, &byName, list, i, 0), Undecided, OA, In, AsIs, R);
    byName.opInfo = (uint64_t)A_name << 1;
    IS(DFGArrayMode_refine(undecided, &w.g, &byName, list, i, 0), Generic, NA, In, AsIs, R);
    IS(REFINE(GetByVal, view, B(7), i, 0, 0), Uint8Array, ONA, Out, AsIs, R);
    IS(REFINE(GetArrayLength, view, B(7), i, 0, outside), Uint8Array, ONA, In, AsIs, R);
    IS(REFINE(PutByValDirect, view, B(7), i, i, 0), Generic, NA, In, AsIs, R);
    CHECK(REFINE(GetByVal, view, B(7), i, 0, resizable).mayBeResizable && !REFINE(GetByVal, view, B(7), i, 0, 0).mayBeResizable);
    IS(REFINE(GetByVal, predictions, B(33) | B(46), i, 0, 0), String, ONA, In, AsIs, R);
    IS(REFINE(GetByVal, predictions, B(16), i, 0, 0), DirectArguments, ONA, In, AsIs, R);
    IS(REFINE(GetByVal, predictions, B(16), i, 0, outside), DirectArguments, NA, Out, AsIs, R);
    IS(REFINE(GetByVal, predictions, B(17), i, 0, outside), Generic, NA, In, AsIs, R);
    IS(REFINE(GetByVal, predictions, B(17), i, 0, 0), ScopedArguments, ONA, In, AsIs, R);
    IS(REFINE(GetByVal, predictions, B(13) | B(46), i, 0, outside), Float64Array, ONA, Out, AsIs, R);
    IS(REFINE(GetArrayLength, DFGArrayMode_withSpeculation(predictions, Array_ToHole), B(13), i, 0, 0), Float64Array, ONA, In, AsIs, R);
    IS(REFINE(GetByVal, predictions, B(13) | B(12), i, 0, 0), Generic, NA, In, AsIs, R);
    IS(REFINE(GetByVal, unprofiled, B(0), i, 0, 0), ForceExit, NA, In, AsIs, R);
    IS(REFINE(GetByVal, unprofiled, B(4), i, 0, 0), Int8Array, NA, In, AsIs, R);
    IS(REFINE(GetByVal, mode(Array_Contiguous, PA, In, AsIs, R), list, i, 0, 0), Contiguous, PA, In, AsIs, R);
    end(&w);
}

static void passing(void *x, void *y)
{
#define PASS(type, arrayClass, action) DFGArrayMode_arrayModesThatPassFiltering(mode(Array_##type, arrayClass, In, AsIs, action))
    CHECK_EQ(PASS(Generic, NA, R), 0xfeff3ffb);
    CHECK_EQ(PASS(Int32, OA, R), M(5) | M(21));
    CHECK_EQ(PASS(Int32, OA, W), M(5));
    CHECK_EQ(PASS(Int32, ONC, R), M(5));
    CHECK_EQ(PASS(Int32, OC, R), M(5) | M(21));
    CHECK_EQ(PASS(Double, PA, R), M(6) | M(7) | M(23));
    CHECK_EQ(PASS(Contiguous, NA, R), M(8));
    CHECK_EQ(PASS(Undecided, OA, R), M(3));
    CHECK_EQ(PASS(ArrayStorage, PA, W), M(10) | M(11));
    CHECK_EQ(PASS(SlowPutArrayStorage, A, W), M(11) | M(13));
    CHECK_EQ(PASS(DirectArguments, NA, R), M(0) | M(10) | M(12));
    CHECK_EQ(PASS(String, NA, R), M(0));
    CHECK_EQ(PASS(ForceExit, NA, R), M(0));
    CHECK_EQ(PASS(Uint8ClampedArray, NA, R), M(20));
    CHECK_EQ(PASS(Float16Array, NA, R), M(22));
    CHECK_EQ(PASS(AnyTypedArray, NA, R), 0xfc5f0000);
    World w;
    begin(&w);
    CHECK(DFGArrayMode_structureWouldPassArrayModeFiltering(mode(Array_Int8Array, NA, In, AsIs, R), S(16)) && !DFGArrayMode_structureWouldPassArrayModeFiltering(mode(Array_Int8Array, NA, In, AsIs, R), S(17)));
    DFGArrayMode any = mode(Array_AnyTypedArray, NA, In, AsIs, R);
    any.mayBeResizable = 1;
    CHECK(DFGArrayMode_structureWouldPassArrayModeFiltering(any, S(17)) && DFGArrayMode_structureWouldPassArrayModeFiltering(mode(Array_DirectArguments, NA, In, AsIs, R), S(18)));
    CHECK(!DFGArrayMode_structureWouldPassArrayModeFiltering(mode(Array_DirectArguments, NA, In, AsIs, R), S(0)) && !DFGArrayMode_structureWouldPassArrayModeFiltering(mode(Array_ScopedArguments, NA, In, AsIs, R), S(18)));
    Structure *two[2];
#define ORIGINALS(type, arrayClass, conversion) DFGArrayMode_originalArrayStructures(mode(Array_##type, arrayClass, In, conversion, R), &w.g, (CodeOrigin){ NULL, 0 }, two)
    CHECK(ORIGINALS(Int32, OA, AsIs) == 2 && two[0] == S(10) && two[1] == S(5));
    CHECK(DFGArrayMode_originalArrayStructures(mode(Array_Int32, OA, In, AsIs, W), &w.g, (CodeOrigin){ NULL, 0 }, two) == 1 && two[0] == S(5));
    CHECK(ORIGINALS(Int32, OA, Conv) == 1 && two[0] == S(5));
    CHECK(ORIGINALS(Double, OC, AsIs) == 1 && two[0] == S(11));
    CHECK(DFGArrayMode_originalArrayStructures(mode(Array_Double, OC, In, AsIs, W), &w.g, (CodeOrigin){ NULL, 0 }, two) == 1 && two[0] == S(6));
    CHECK(ORIGINALS(Contiguous, OC, Conv) == 1 && two[0] == S(7));
    CHECK(ORIGINALS(Contiguous, ONC, AsIs) == 1 && two[0] == S(7));
    CHECK(ORIGINALS(Undecided, OA, AsIs) == 1 && two[0] == S(4));
    CHECK(ORIGINALS(ArrayStorage, OA, AsIs) == 1 && two[0] == S(8));
    CHECK(ORIGINALS(Int32, A, AsIs) == 0 && ORIGINALS(Int32, ONA, AsIs) == 0 && ORIGINALS(Int16Array, ONA, AsIs) == 0);
    CHECK(ORIGINALS(Int8Array, ONA, AsIs) == 1 && two[0] == S(16));
    end(&w);
}

/// What a check asks of one structure.
static bool wouldPass(World *w, DFGArrayMode m, int i)
{
    (void)w;
    if (!DFGArrayMode_structureWouldPassArrayModeFiltering(m, S(i)))
        return false;
    if (DFGArrayMode_isJSArrayWithOriginalStructure(m)) {
        if (i < 4 || i > 12)
            return false;
        if (m.arrayClass == Array_OriginalCopyOnWriteArray && m.action == Array_Read)
            return (structureRows[i].mode & CopyOnWrite) != 0;
    }
    return true;
}
/// If a value has passed already, each structure that it may have now passes the check, for a set that an effect has clobbered too.
/// JavaScriptCore let a clobbered set pass for SlowPutArrayStorage; that is repaired here (our own description).
static void checkedAlready(void *x, void *y)
{
    World w;
    begin(&w);
    DFGNode node = { .op = DFG_CheckArray };
    uint64_t seed = 88172645463325252u;
    int yes = 0, no = 0;
    for (int round = 0; round < 60000; round++) {
        seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
        uint32_t bits = (uint32_t)(seed >> 16);
        DFGArrayMode m = mode(Array_Undecided + bits % 6, bits >> 4 & 7, In, AsIs, bits >> 7 & 1);
        if (m.arrayClass > PA || (m.type == Array_SlowPutArrayStorage && DFGArrayMode_isJSArrayWithOriginalStructure(m)))
            continue;
        Structure *some[2] = { S(bits >> 8 & 15), S(bits >> 12 & 15) };
        DFGAbstractValue v = { .effectEpoch = 3 };
        DFGAbstractValue_setStructures(&v, &w.g, &(StructureSet){ 1 + (some[0] != some[1] && (bits >> 16 & 1)), 2, some });
        bool clobbered = (bits >> 17 & 7) == 0;
        if (clobbered)
            DFGAbstractValue_clobberStructures(&v, &w.g);
        if ((bits >> 20 & 7) == 0)
            v.arrayModes = ALL_ARRAY_MODES;
        bool checked = DFGArrayMode_alreadyChecked(m, &w.g, &node, &v), all = true;
        for (int i = 0; i < 16; i++) {
            if (clobbered || DFGStructureAbstractValue_contains(&v.structure, S(i)))
                all &= wouldPass(&w, m, i);
        }
        checked ? yes++ : no++;
        CHECK(!checked || all);
        if (v.arrayModes != ALL_ARRAY_MODES)
            CHECK(checked || !all);
    }
    CHECK(yes > 1000 && no > 1000);
    DFGAbstractValue v = { .type = B(33), .effectEpoch = 3 };
#define CHECKED(type) DFGArrayMode_alreadyChecked(mode(Array_##type, NA, In, AsIs, R), &w.g, &node, &v)
    CHECK(CHECKED(String) && CHECKED(Generic) && !CHECKED(ForceExit) && !CHECKED(Int8Array));
    DFGAbstractValue_setStructure(&v, &w.g, S(10));
    CHECK(DFGArrayMode_alreadyChecked(mode(Array_Int32, OA, In, AsIs, R), &w.g, &node, &v) && !DFGArrayMode_alreadyChecked(mode(Array_Int32, OA, In, AsIs, W), &w.g, &node, &v));
    DFGAbstractValue_setStructure(&v, &w.g, S(5));
    CHECK(DFGArrayMode_alreadyChecked(mode(Array_Int32, OA, In, AsIs, W), &w.g, &node, &v));
    DFGAbstractValue_setStructure(&v, &w.g, S(16));
    CHECK(CHECKED(Int8Array) && CHECKED(AnyTypedArray) && !CHECKED(Uint8Array) && !CHECKED(DirectArguments));
    DFGArrayMode resizableInt8 = mode(Array_Int8Array, NA, In, AsIs, R), resizableAny = mode(Array_AnyTypedArray, NA, In, AsIs, R);
    resizableInt8.mayBeResizable = 1;
    resizableAny.mayBeResizable = 1;
    DFGAbstractValue_setStructure(&v, &w.g, S(17));
    CHECK(!CHECKED(Int8Array) && !CHECKED(AnyTypedArray) && DFGArrayMode_alreadyChecked(resizableInt8, &w.g, &node, &v) && DFGArrayMode_alreadyChecked(resizableAny, &w.g, &node, &v));
    DFGAbstractValue_setStructures(&v, &w.g, &(StructureSet){ 2, 2, (Structure *[]){ S(16), S(17) } });
    CHECK(!CHECKED(Int8Array) && !CHECKED(AnyTypedArray) && DFGArrayMode_alreadyChecked(resizableInt8, &w.g, &node, &v) && DFGArrayMode_alreadyChecked(resizableAny, &w.g, &node, &v));
    DFGAbstractValue_setStructure(&v, &w.g, S(16));
    DFGAbstractValue_clobberStructures(&v, &w.g);
    CHECK(!CHECKED(Int8Array) && !CHECKED(AnyTypedArray) && DFGArrayMode_alreadyChecked(resizableInt8, &w.g, &node, &v) && DFGArrayMode_alreadyChecked(resizableAny, &w.g, &node, &v));
    DFGAbstractValue_setType(&v, &w.g, B(4) | B(7));
    CHECK(!CHECKED(Int8Array) && !CHECKED(AnyTypedArray) && !DFGArrayMode_alreadyChecked(resizableInt8, &w.g, &node, &v) && DFGArrayMode_alreadyChecked(resizableAny, &w.g, &node, &v));
    v.type = B(17);
    CHECK(CHECKED(ScopedArguments) && !CHECKED(DirectArguments));
    end(&w);
}

static void questions(void *x, void *y)
{
    enum { TYPES = 27 };
    static const struct { const char *name; bool (*ask)(DFGArrayMode m); uint32_t yes; } rows[] = {
        { "usesButterfly", DFGArrayMode_usesButterfly, 0xfc0 }, { "lengthNeedsStorage", DFGArrayMode_lengthNeedsStorage, 0xfc0 }, { "canCSEStorage", DFGArrayMode_canCSEStorage, 0x7ffcfa0 },
        { "isSpecific", DFGArrayMode_isSpecific, 0x7ffffe0 }, { "benefitsFromOriginalArray", DFGArrayMode_benefitsFromOriginalArray, 0x7c0 },
        { "supportsSelfLength of a list", DFGArrayMode_supportsSelfLength, 0x4003fe2 },
    };
    CHECK_EQ(Array_AnyTypedArray, TYPES - 1);
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        uint32_t yes = 0;
        for (int type = 0; type < TYPES; type++)
            yes |= rows[i].ask(mode(type, A, In, AsIs, R)) ? M(type) : 0;
        if (yes != rows[i].yes)
            fprintf(stderr, "%s: 0x%x, expected 0x%x\n", rows[i].name, yes, rows[i].yes);
        CHECK(yes == rows[i].yes);
    }
    uint32_t lowers = 0, views = 0, put = 0, shapes = 0;
    for (int type = 0; type < TYPES; type++) {
        lowers |= DFG_permitsBoundsCheckLowering(type) ? M(type) : 0;
        views |= DFGArrayMode_isSomeTypedArrayView(mode(type, NA, In, AsIs, R)) ? M(type) : 0;
        put |= DFGArrayMode_modeForPut(mode(type, PA, Out, Conv, W)).type != type ? M(type) : 0;
        shapes += DFG_toIndexingShape(type);
        if (type != Array_AnyTypedArray && DFG_toTypedArrayType(type) != CellType)
            CHECK(DFG_toArrayType(DFG_toTypedArrayType(type)) == (DFGArrayType)type && speculationFromTypedArrayType(DFG_toTypedArrayType(type)) == B(4 + type - Array_Int8Array));
    }
    CHECK_EQ(lowers, 0x7ffcf80);
    CHECK_EQ(views, 0x7ffc000);
    CHECK_EQ(put, 0x3020);
    CHECK_EQ(shapes, 2 + 4 + 6 + 8 + 10 + 12);
    IS(DFGArrayMode_modeForPut(mode(Array_String, PA, Out, Conv, W)), Generic, NA, Sane, AsIs, R);
    CHECK(!DFGArrayMode_supportsSelfLength(mode(Array_Int32, NA, In, AsIs, R)) && !DFGArrayMode_supportsSelfLength(mode(Array_Int32, PA, In, AsIs, R)));
    CHECK(DFG_refineTypedArrayType(Array_Int8Array, Int8ArrayType) == Array_Int8Array && DFG_refineTypedArrayType(Array_Int8Array, Uint8ArrayType) == Array_AnyTypedArray);
    CHECK(DFG_refineTypedArrayType(Array_Generic, Int8ArrayType) == Array_Generic && DFG_refineTypedArrayType(Array_AnyTypedArray, DataViewType) == Array_Generic && DFG_refineTypedArrayType(Array_AnyTypedArray, Int8ArrayType) == Array_AnyTypedArray);
    CHECK(DFGArrayMode_equals(mode(Array_Int32, A, In, AsIs, R), mode(Array_Int32, A, In, AsIs, W)) && !DFGArrayMode_equals(mode(Array_Int32, A, In, AsIs, R), mode(Array_Int32, A, In, Conv, R)));
    CHECK(DFGArrayMode_permitsBoundsCheckLowering(mode(Array_Int32, A, Sane, AsIs, R)) && !DFGArrayMode_permitsBoundsCheckLowering(mode(Array_Int32, A, Hole, AsIs, R)));
    CHECK(!DFGArrayMode_isOutOfBounds(mode(Array_Int32, A, Hole, AsIs, R)) && DFGArrayMode_isOutOfBounds(mode(Array_Int32, A, OutSane, AsIs, R)) && !DFGArrayMode_isEffectfulOutOfBounds(mode(Array_Int32, A, OutSane, AsIs, R)));
}

static void addAll(void)
{
    World w;
    begin(&w);
    end(&w);
    Test_add("observed", observed, NULL, NULL);
    Test_add("every profile", everyProfile, NULL, NULL);
    Test_add("refining", refining, NULL, NULL);
    Test_add("passing", passing, NULL, NULL);
    Test_add("checked already", checkedAlready, NULL, NULL);
    Test_add("questions", questions, NULL, NULL);
}
int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
