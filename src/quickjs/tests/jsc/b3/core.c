/// Constant folding with answers typed by hand, effects, keys, insertion sets, use counts, phis, the numbers of values, dead blocks and the text.
#include <math.h>
#include <stdio.h>
#include "../B3Reader.h"
#include "../../../jsc/b3/B3Internal.h"

static uint32_t tried, wrong;
#define CHECK(condition) (tried++, (condition) ? (void)0 : (void)(wrong++, fprintf(stderr, "core.c:%d: %s\n", __LINE__, #condition)))
#define BITS(v) (((const B3ConstValue *)(v))->bits)
#define I32(v) (((const B3ConstValue *)(v))->i32)
#define F32(v) (((const B3ConstValue *)(v))->f32)
#define F64(v) (((const B3ConstValue *)(v))->f64)

static void folding(B3Procedure *p)
{
#define i(x) B3Procedure_addInt32Constant(p, NULL, (x))
#define l(x) B3Procedure_addInt64Constant(p, NULL, (x))
#define d(x) B3Procedure_addDoubleConstant(p, NULL, (x))
#define f(x) B3Procedure_addFloatConstant(p, NULL, (x))
    CHECK(I32(B3Value_addConstant(p, i(INT32_MAX), i(1))) == INT32_MIN);
    CHECK(BITS(B3Value_addConstant(p, l(INT64_MAX), l(1))) == UINT64_C(0x8000000000000000));
    CHECK(!B3Value_addConstant(p, i(1), l(1)));
    CHECK(F64(B3Value_addConstantInt32(p, d(0.5), -1)) == -0.5);
    CHECK(BITS(B3Value_addConstantInt32(p, l(5), -6)) == UINT64_MAX);
    CHECK(I32(B3Value_subConstant(p, i(INT32_MIN), i(1))) == INT32_MAX);
    CHECK(I32(B3Value_mulConstant(p, i(65536), i(65537))) == 65536);
    CHECK(I32(B3Value_mulHighConstant(p, i(-1), i(1))) == -1);
    CHECK(I32(B3Value_uMulHighConstant(p, i(-1), i(-1))) == -2);
    CHECK(BITS(B3Value_mulHighConstant(p, l(-3), l(INT64_C(1) << 62))) == (uint64_t)-1);
    CHECK(BITS(B3Value_uMulHighConstant(p, l(-1), l(-1))) == UINT64_MAX - 1);
    CHECK(!B3Value_checkAddConstant(p, i(INT32_MAX), i(1)) && I32(B3Value_checkAddConstant(p, i(INT32_MAX), i(-1))) == INT32_MAX - 1);
    CHECK(!B3Value_checkSubConstant(p, i(INT32_MIN), i(1)) && !B3Value_checkSubConstant(p, l(INT64_MIN), l(1)));
    CHECK(!B3Value_checkMulConstant(p, i(65536), i(32768)) && I32(B3Value_checkMulConstant(p, i(-65536), i(32768))) == INT32_MIN);
    CHECK(!B3Value_checkMulConstant(p, l(INT64_MIN), l(-1)));
    CHECK(I32(B3Value_divConstant(p, i(7), i(0))) == 0 && I32(B3Value_divConstant(p, i(INT32_MIN), i(-1))) == INT32_MIN && I32(B3Value_divConstant(p, i(-7), i(2))) == -3);
    CHECK(BITS(B3Value_divConstant(p, l(INT64_MIN), l(-1))) == UINT64_C(0x8000000000000000));
    CHECK(I32(B3Value_modConstant(p, i(-7), i(2))) == -1 && I32(B3Value_modConstant(p, i(7), i(0))) == 0 && I32(B3Value_modConstant(p, i(INT32_MIN), i(-1))) == 0);
    CHECK(I32(B3Value_uDivConstant(p, i(-1), i(2))) == INT32_MAX && I32(B3Value_uDivConstant(p, i(5), i(0))) == 0);
    CHECK(I32(B3Value_uModConstant(p, i(-1), i(10))) == 5);
    CHECK(F64(B3Value_modConstant(p, d(-5.5), d(2))) == -1.5 && !B3Value_modConstant(p, f(5), f(2)));
    CHECK(isinf(F64(B3Value_divConstant(p, d(1), d(0)))));
    CHECK(I32(B3Value_shlConstant(p, i(1), i(33))) == 2 && BITS(B3Value_shlConstant(p, l(1), i(33))) == UINT64_C(1) << 33 && !B3Value_shlConstant(p, l(1), l(1)));
    CHECK(I32(B3Value_sShrConstant(p, i(-8), i(1))) == -4 && I32(B3Value_zShrConstant(p, i(-8), i(1))) == 0x7ffffffc);
    CHECK(I32(B3Value_rotRConstant(p, i(1), i(1))) == INT32_MIN && I32(B3Value_rotLConstant(p, i(INT32_MIN), i(1))) == 1 && I32(B3Value_rotLConstant(p, i(6), i(0))) == 6);
    CHECK(BITS(B3Value_rotRConstant(p, l(1), i(65))) == UINT64_C(1) << 63 && BITS(B3Value_rotLConstant(p, l(3), i(63))) == (UINT64_C(1) << 63 | 1));
    CHECK(I32(B3Value_bitXorConstant(p, i(6), i(3))) == 5 && I32(B3Value_bitAndConstant(p, i(6), i(3))) == 2 && I32(B3Value_bitOrConstant(p, i(6), i(3))) == 7);
    CHECK(F64(B3Value_bitXorConstant(p, d(2), d(-0.0))) == -2 && F32(B3Value_bitAndConstant(p, f(-3), f(-3))) == -3);
    CHECK(BITS(B3Value_fMaxConstant(p, d(-0.0), d(0.0))) == 0 && BITS(B3Value_fMinConstant(p, d(0.0), d(-0.0))) == UINT64_C(1) << 63);
    CHECK(isnan(F64(B3Value_fMaxConstant(p, d(1), d(NAN)))) && F64(B3Value_fMinConstant(p, d(3), d(2))) == 2 && F32(B3Value_fMaxConstant(p, f(3), f(4))) == 4);
    CHECK(!B3Value_fMaxConstant(p, i(1), i(2)));
    CHECK(I32(B3Value_negConstant(p, i(INT32_MIN))) == INT32_MIN && !B3Value_checkNegConstant(p, i(INT32_MIN)) && I32(B3Value_checkNegConstant(p, i(4))) == -4);
    CHECK(signbit(F64(B3Value_negConstant(p, d(0)))) && !B3Value_checkNegConstant(p, d(1)));
    CHECK(I32(B3Value_bitwiseCastConstant(p, f(1))) == 0x3f800000 && BITS(B3Value_bitwiseCastConstant(p, d(1))) == UINT64_C(0x3ff0000000000000));
    CHECK(B3Value_bitwiseCastConstant(p, i(0))->type == B3_Float && B3Value_bitwiseCastConstant(p, l(0))->type == B3_Double);
    CHECK(F64(B3Value_iToDConstant(p, i(-3))) == -3 && F32(B3Value_iToFConstant(p, i(16777217))) == 16777216.f && F64(B3Value_iToDConstant(p, l(INT64_MIN))) == -9223372036854775808.0);
    CHECK(F64(B3Value_ceilConstant(p, d(-0.5))) == 0 && signbit(F64(B3Value_ceilConstant(p, d(-0.5)))) && F64(B3Value_floorConstant(p, d(-0.5))) == -1 && F64(B3Value_fTruncConstant(p, d(-1.5))) == -1);
    CHECK(F64(B3Value_sqrtConstant(p, d(9))) == 3 && F64(B3Value_absConstant(p, d(-9))) == 9 && !B3Value_sqrtConstant(p, i(9)));
    B3Value *dirty = l((int64_t)UINT64_C(0xffff000000000123));
    CHECK(BITS(B3Value_purifyNaNConstant(p, B3Value_bitwiseCastConstant(p, dirty))) == UINT64_C(0x7ff8000000000000));

    B3Value *unknown = B3Procedure_add(p, B3Kind_make(B3_Opaque), B3_Int32, NULL, 1, (B3Value *[]){ i(1) });
    CHECK(B3Value_lessThanConstant(i(INT32_MAX), unknown) == TriState_False && B3Value_lessThanConstant(i(1), unknown) == TriState_Indeterminate && B3Value_lessThanConstant(i(-1), i(1)) == TriState_True);
    CHECK(B3Value_greaterThanConstant(l(INT64_MIN), unknown) == TriState_False && B3Value_lessEqualConstant(i(INT32_MIN), unknown) == TriState_True && B3Value_greaterEqualConstant(i(INT32_MAX), unknown) == TriState_True);
    CHECK(B3Value_aboveConstant(i(0), unknown) == TriState_False && B3Value_belowConstant(i(-1), unknown) == TriState_False);
    CHECK(B3Value_aboveEqualConstant(i(-1), unknown) == TriState_True && B3Value_belowEqualConstant(i(0), unknown) == TriState_True);
    CHECK(B3Value_aboveConstant(i(-1), i(1)) == TriState_True && B3Value_belowConstant(l(1), l(-1)) == TriState_True);
    CHECK(B3Value_equalConstant(d(NAN), d(NAN)) == TriState_False && B3Value_notEqualConstant(d(NAN), d(NAN)) == TriState_True && B3Value_equalConstant(i(1), l(1)) == TriState_Indeterminate);
    CHECK(B3Value_equalOrUnorderedConstant(d(NAN), unknown) == TriState_True && B3Value_equalOrUnorderedConstant(f(1), f(NAN)) == TriState_True && B3Value_equalOrUnorderedConstant(d(1), d(2)) == TriState_False);
    CHECK(B3Value_asTriState(d(NAN)) == TriState_True && B3Value_asTriState(d(-0.0)) == TriState_False && B3Value_asTriState(unknown) == TriState_Indeterminate);
    CHECK(B3Value_isRounded(d(3)) && !B3Value_isRounded(d(3.5)) && !B3Value_isRounded(d(INFINITY)));

    B3Value *less = B3Procedure_add(p, B3Kind_make(B3_LessThan), B3_Int32, NULL, 2, (B3Value *[]){ i(1), i(2) });
    B3Value *lessDouble = B3Procedure_add(p, B3Kind_make(B3_LessThan), B3_Int32, NULL, 2, (B3Value *[]){ d(1), d(2) });
    CHECK(B3Value_invertedCompare(p, less)->kind.opcode == B3_GreaterEqual && !B3Value_invertedCompare(p, lessDouble) && !B3Value_invertedCompare(p, unknown));
    CHECK(B3Value_returnsBool(less) && B3Value_returnsBool(i(1)) && !B3Value_returnsBool(i(2)) && !B3Value_returnsBool(l(1)));

    B3ValueKey a = B3Value_key(i(-1)), b = B3Value_key(i(-1)), c = B3Value_key(l(-1)), zero = B3Value_key(d(0)), minus = B3Value_key(d(-0.0));
    CHECK(!memcmp(&a, &b, sizeof a) && B3ValueKey_hash(&a) == B3ValueKey_hash(&b) && memcmp(&a, &c, sizeof a) && memcmp(&zero, &minus, sizeof zero));
    CHECK(B3Value_key(less).child[1] == less->child[1]->index);
}

static void effects(void)
{
    B3Effects none = { 0 }, call = B3Effects_forCall(), check = B3Effects_forCheck(), load = { .reads = { 10, 20 }, .controlDependent = true }, store = { .writes = { 19, 30 }, .controlDependent = true };
    B3Effects next = { .writes = { 20, 30 } }, upsilon = { .writesLocalState = true }, phi = { .readsLocalState = true }, end = { .terminal = true }, pinned = { .writesPinned = true }, readsPinned = { .readsPinned = true };
    const struct { B3Effects *a, *b; bool answer; } rows[] = {
        { &none, &call, false }, { &call, &call, true }, { &load, &load, false }, { &load, &store, true }, { &load, &next, false }, { &store, &store, true }, { &check, &load, true }, { &check, &check, false },
        { &check, &next, true }, { &check, &upsilon, false }, { &upsilon, &phi, true }, { &phi, &phi, false }, { &upsilon, &upsilon, true }, { &end, &upsilon, true }, { &end, &phi, false }, { &end, &load, true },
        { &end, &end, true }, { &end, &check, false }, { &pinned, &readsPinned, true }, { &readsPinned, &readsPinned, false }, { &end, &none, false }, { &check, &pinned, true },
    };
    for (size_t n = 0; n < sizeof rows / sizeof *rows; n++) {
        tried++;
        if (B3Effects_interferes(rows[n].a, rows[n].b) != rows[n].answer || B3Effects_interferes(rows[n].b, rows[n].a) != rows[n].answer) {
            wrong++;
            fprintf(stderr, "effects, row %zu\n", n);
        }
    }
    CHECK(!B3Effects_mustExecute(&load) && B3Effects_mustExecute(&store) && B3Effects_mustExecute(&check) && B3Effects_mustExecute(&end) && !B3Effects_writesAny(&check));
}

static void graph(B3Procedure *p)
{
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *v[6];
    for (int n = 0; n < 6; n++)
        v[n] = B3Procedure_addInt32Constant(p, NULL, n);
    B3BasicBlock_append(p, block, v[0]);
    B3BasicBlock_append(p, block, v[1]);
    B3InsertionSet set;
    B3InsertionSet_init(&set, p);
    B3InsertionSet_insertValue(&set, 2, v[2]);
    B3InsertionSet_insertValue(&set, 0, v[3]);
    B3InsertionSet_insertValue(&set, 1, v[4]);
    B3InsertionSet_insertValue(&set, 0, v[5]);
    CHECK(B3InsertionSet_execute(&set, block) == 4 && block->values.size == 6);
    const int order[] = { 3, 5, 0, 4, 1, 2 };
    for (int n = 0; n < 6; n++)
        CHECK(block->values.data[n] == v[order[n]] && v[n]->owner == block);
    B3Value *bottom = B3InsertionSet_insertBottom(&set, 1, NULL, B3_Double);
    CHECK(bottom == B3InsertionSet_insertBottom(&set, 1, NULL, B3_Double) && bottom != B3InsertionSet_insertBottom(&set, 1, NULL, B3_Int64));
    CHECK(bottom == B3InsertionSet_insertBottom(&set, 0, NULL, B3_Double));
    CHECK(B3InsertionSet_execute(&set, block) == 2 && block->values.data[0] == bottom && B3InsertionSet_insertBottom(&set, 0, NULL, B3_Double) != bottom);

    uint32_t number = v[2]->index;
    B3Procedure_deleteValue(p, v[2]);
    CHECK(B3Procedure_addInt32Constant(p, NULL, 1)->index == number && B3Procedure_addInt32Constant(p, NULL, 1)->index == p->values.size - 1);

    B3Value *twice = B3Procedure_add(p, B3Kind_make(B3_Add), B3_Int32, NULL, 2, (B3Value *[]){ v[0], v[0] });
    B3Value *once = B3Procedure_add(p, B3Kind_make(B3_Add), B3_Int32, NULL, 2, (B3Value *[]){ v[0], twice });
    B3UseCounts counts = B3UseCounts_new(p);
    CHECK(counts.counts[v[0]->index].numUses == 3 && counts.counts[v[0]->index].numUsingInstructions == 2 && counts.counts[twice->index].numUses == 1 && !counts.counts[once->index].numUses);

    B3Value *phi[2], *upsilon[4], *from[4];
    for (int n = 0; n < 2; n++)
        phi[n] = B3Procedure_add(p, B3Kind_make(B3_Phi), B3_Int32, NULL, 0, NULL);
    from[0] = v[0], from[1] = phi[1], from[2] = phi[0], from[3] = v[1];
    for (int n = 0; n < 4; n++) {
        upsilon[n] = B3Procedure_add(p, B3Kind_make(B3_Upsilon), B3_Void, NULL, 1, &from[n]);
        ((B3UpsilonValue *)upsilon[n])->phi = phi[n / 2];
    }
    B3PhiChildren children = B3PhiChildren_new(p);
    CHECK(children.phis.size == 2 && children.upsilons[phi[0]->index].size == 2);
    CHECK(B3PhiChildren_transitivelyUses(p, &children, phi[0], v[1]) && B3PhiChildren_transitivelyUses(p, &children, phi[1], v[0]) && !B3PhiChildren_transitivelyUses(p, &children, phi[0], v[3]));

    B3Value *identity = B3Procedure_add(p, B3Kind_make(B3_Neg), B3_Int32, NULL, 1, &v[0]), *user = B3Procedure_add(p, B3Kind_make(B3_Neg), B3_Int32, NULL, 1, &identity);
    uint32_t index = identity->index;
    B3Value_replaceWithIdentity(identity, v[1]);
    CHECK(identity->index == index && B3Value_performSubstitution(user) && user->child[0] == v[1] && !B3Value_performSubstitution(user));

    B3Value *check = B3Procedure_add(p, B3Kind_make(B3_Check), B3_Void, NULL, 1, &v[0]);
    B3StackmapValue_append(p, (B3StackmapValue *)check, v[1], B3ValueRep_make(B3ValueRep_ColdAny));
    B3StackmapValue *copy = (B3StackmapValue *)B3Procedure_clone(p, check);
    copy->reps.data[0].kind = B3ValueRep_SomeRegister;
    copy->base.list.data[1] = v[3];
    CHECK(((B3StackmapValue *)check)->reps.data[0].kind == B3ValueRep_WarmAny && check->list.data[1] == v[1] && copy->base.index != check->index && !copy->base.owner);

    B3BasicBlock *next = B3Procedure_addBlock(p, 2);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, NULL, 0, NULL));
    B3BasicBlock_setSuccessor(block, (B3FrequentedBlock){ next, FrequencyClass_Rare });
    B3BasicBlock_append(p, next, v[3]);
    B3Value *ret = B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 0, NULL);
    B3BasicBlock_append(p, next, ret);
    B3Procedure_resetReachability(p);
    CHECK(B3Procedure_dominators(p));
    B3BlockInsertionSet blocks = { .proc = p };
    uint32_t at = 1;
    B3BasicBlock *before = B3BlockInsertionSet_splitForward(&blocks, next, &at, NULL, NAN);
    CHECK(B3BlockInsertionSet_execute(&blocks) && !at && before->index == 1 && next->index == 2 && p->blocks.size == 3 && before->frequency == 2);
    CHECK(!p->dominators && before->values.data[0]->owner == before && before->values.data[1]->owner == before && ret->owner == next);
    CHECK(before->values.size == 2 && before->values.data[0] == v[3] && before->values.data[1]->kind.opcode == B3_Jump && next->values.size == 1 && next->values.data[0] == ret);
    CHECK(block->successors.data[0].block == before && block->successors.data[0].frequency == FrequencyClass_Rare && next->predecessors.size == 1 && next->predecessors.data[0] == before);
}

static B3Value *put(B3Procedure *p, B3BasicBlock *block, B3Kind kind, B3Type type, uint32_t count, B3Value *a, B3Value *b, B3Value *c)
{
    B3Value *v = B3Procedure_add(p, kind, type, NULL, count, (B3Value *[]){ a, b, c });
    B3BasicBlock_append(p, block, v);
    return v;
}

static void reachability(B3Procedure *p)
{
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1), *dead = B3Procedure_addBlock(p, 1), *end = B3Procedure_addBlock(p, 1);
    B3Value *one = put(p, entry, B3Kind_make(B3_Const32), B3_Int32, 0, 0, 0, 0), *upsilon = put(p, entry, B3Kind_make(B3_Upsilon), B3_Void, 1, one, 0, 0);
    put(p, entry, B3Kind_make(B3_Branch), B3_Void, 1, one, 0, 0);
    B3BasicBlock_setSuccessors(entry, (B3FrequentedBlock){ end, FrequencyClass_Normal }, (B3FrequentedBlock){ end, FrequencyClass_Rare });
    B3Value *phi = put(p, dead, B3Kind_make(B3_Phi), B3_Int32, 0, 0, 0, 0);
    ((B3UpsilonValue *)upsilon)->phi = phi;
    put(p, dead, B3Kind_make(B3_Jump), B3_Void, 0, 0, 0, 0);
    B3BasicBlock_setSuccessor(dead, (B3FrequentedBlock){ end, FrequencyClass_Normal });
    put(p, end, B3Kind_make(B3_Return), B3_Void, 0, 0, 0, 0);
    B3Value *orphan = B3Procedure_add(p, B3Kind_make(B3_Upsilon), B3_Void, NULL, 1, &one);
    uint32_t number = phi->index;
    B3Procedure_resetReachability(p);
    CHECK(orphan->kind.opcode == B3_Upsilon && !((B3UpsilonValue *)orphan)->phi);
    CHECK(end->predecessors.size == 1 && end->predecessors.data[0] == entry);
    CHECK(!p->blocks.data[1] && !p->values.data[number] && upsilon->kind.opcode == B3_Nop && !upsilon->shape);
    CFG cfg = B3Procedure_cfg(p);
    const uint32_t *list;
    CHECK(cfg.numNodes(p) == 3 && !cfg.isThere(p, 1) && cfg.successors(p, 0, &list) == 2 && list[0] == 2 && list[1] == 2 && cfg.predecessors(p, 2, &list) == 1 && !list[0]);
}

typedef struct Text { char data[4096]; size_t size; } Text;

static void append(void *data, const char *piece)
{
    Text *t = data;
    size_t length = strlen(piece);
    if (t->size + length < sizeof t->data) {
        memcpy(t->data + t->size, piece, length + 1);
        t->size += length;
    }
}

/// Typed after the `dumpMeta` of JavaScriptCore's values, for what the dumps of React do not have.
static void text(B3Procedure *p)
{
    static const char wanted[] =
        "Opt Level: 2\n"
        "b3  BB#0: ; frequency = 1.000000\n"
        "b3      Int64 b@0 = ArgumentReg(%rdi)\n"
        "b3      Int64 b@1 = Load<Traps>(b@0, offset = 8, range = 5...9, ExitsSideways|ControlDependent|Reads:Top)\n"
        "b3      Int32 b@2 = Const32(7)\n"
        "b3      Int32 b@3 = AtomicXchgAdd($7(b@2), b@0, width = 32, range = Top, fenceRange = Top, ControlDependent|Fence|Writes:Top|Reads:Top)\n"
        "b3      Void b@4 = Fence(Fence|Writes:Top|Reads:Top)\n"
        "b3      Int32 b@5 = Div<Chill>($7(b@2), $7(b@2), ControlDependent)\n"
        "b3      Float b@6 = ConstFloat(1.500000e+00(1069547520))\n"
        "b3      Void b@7 = MemoryMove(b@0, b@0, b@0, readRange = Top, writeRange = Top, gcSafe = false, ControlDependent|Writes:Top|Reads:Top)\n"
        "b3      Int64, Double b@8 = Patchpoint(b@0:Register(%rdi), generator = (nil), resultConstraints = [SomeRegister, StackArgument(16)], numGPScratchRegisters = 2, "
        "ExitsSideways|ControlDependent|WritesPinned|ReadsPinned|Fence|Writes:Top|Reads:Top)\n"
        "b3      Double b@9 = Extract(b@8, <<1)\n"
        "b3      Void b@10 = Set(b@9, var0, WritesLocalState)\n"
        "b3      Void b@11 = Return($1.500000(b@6), Terminal)\n"
        "b3  Variables:\n"
        "b3      Double var0\n";
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *l = put(p, block, B3Kind_make(B3_ArgumentReg), B3_Int64, 0, 0, 0, 0);
    ((B3ArgumentRegValue *)l)->reg = argumentGPR0;
    B3MemoryValue *load = (B3MemoryValue *)put(p, block, B3Kind_trapping(B3_Load), B3_Int64, 1, l, 0, 0);
    load->offset = 8;
    load->range = (B3HeapRange){ 5, 9 };
    B3Value *seven = put(p, block, B3Kind_make(B3_Const32), B3_Int32, 0, 0, 0, 0);
    ((B3ConstValue *)seven)->i32 = 7;
    put(p, block, B3Kind_make(B3_AtomicXchgAdd), B3_Int32, 2, seven, l, 0);
    put(p, block, B3Kind_make(B3_Fence), B3_Void, 0, 0, 0, 0);
    put(p, block, B3Kind_chill(B3_Div), B3_Int32, 2, seven, seven, 0);
    B3Value *f = put(p, block, B3Kind_make(B3_ConstFloat), B3_Float, 0, 0, 0, 0);
    ((B3ConstValue *)f)->f32 = 1.5f;
    put(p, block, B3Kind_make(B3_MemoryMove), B3_Void, 3, l, l, l);
    B3PatchpointValue *patch = (B3PatchpointValue *)put(p, block, B3Kind_make(B3_Patchpoint), B3Procedure_addTuple(p, (B3Type[]){ B3_Int64, B3_Double }, 2), 0, 0, 0, 0);
    B3StackmapValue_append(p, &patch->stackmap, l, B3ValueRep_reg(argumentGPR0));
    B3ValueRep argument = B3ValueRep_make(B3ValueRep_StackArgument);
    argument.offset = 16;
    Vector_append(p->arena, &patch->resultConstraints, B3ValueRep_make(B3ValueRep_SomeRegister));
    Vector_append(p->arena, &patch->resultConstraints, argument);
    patch->numGPScratchRegisters = 2;
    B3Value *part = put(p, block, B3Kind_make(B3_Extract), B3_Double, 1, &patch->stackmap.base, 0, 0);
    ((B3ExtractValue *)part)->index = 1;
    ((B3VariableValue *)put(p, block, B3Kind_make(B3_Set), B3_Void, 1, part, 0, 0))->variable = B3Procedure_addVariable(p, B3_Double);
    put(p, block, B3Kind_make(B3_Return), B3_Void, 1, f, 0, 0);
    static Text got, again;
    B3Procedure_dump(p, append, &got);
    CHECK(!strcmp(got.data, wanted));
    if (strcmp(got.data, wanted))
        fputs(got.data, stderr);
    B3_validate(p, NULL);
    const char *at = wanted, *error = NULL;
    B3Procedure *read = B3Reader_read(p->arena, &at, &error);
    CHECK(read && !*at);
    if (!read) {
        fprintf(stderr, "wanted %s in %s", error, at);
        return;
    }
    B3Procedure_dump(read, append, &again);
    CHECK(!strcmp(again.data, wanted));

    p->optLevel = 2;
    patch->stackmap.earlyClobbered.bits = RegisterSet_bit(argumentGPR0);
    B3Procedure_addFastConstant(p, seven);
    static Text complete, completeAgain;
    B3Procedure_dumpWith(p, true, append, &complete);
    CHECK(strstr(complete.data, "earlyClobbered = [%rdi], lateClobbered = [], usedRegisters = []") && strstr(complete.data, "Fast constants: Const32(7)\n"));
    at = complete.data;
    read = B3Reader_read(p->arena, &at, &error);
    CHECK(read && ((B3StackmapValue *)read->values.data[patch->stackmap.base.index])->earlyClobbered.bits == RegisterSet_bit(argumentGPR0));
    B3Procedure_dumpWith(read, true, append, &completeAgain);
    CHECK(!strcmp(complete.data, completeAgain.data));
    char *width = strstr(complete.data, "width = 32");
    CHECK(width);
    if (width) {
        memcpy(width + strlen("width = "), "24", 2);
        at = complete.data;
        CHECK(!B3Reader_read(p->arena, &at, &error) && !strcmp(error, "an atomic width"));
    }
}

static void readerCases(B3Procedure *p)
{
    B3Type types[65];
    for (unsigned i = 0; i < 65; i++)
        types[i] = B3_Int32;
    B3Procedure_addVariable(p, B3Procedure_addTuple(p, types, 1));
    B3Procedure_addVariable(p, B3Procedure_addTuple(p, types, 65));
    Text dump = { 0 };
    B3Procedure_dump(p, append, &dump);
    const char *at = dump.data, *error = NULL;
    B3Procedure *read = B3Reader_read(p->arena, &at, &error);
    CHECK(read && !*at && read->tuples.size == 2 && read->tuples.data[0].count == 1 && read->tuples.data[1].count == 65);
    CHECK(read && read->variables.size == 2 && read->variables.data[0]->type == B3_Tuple && read->variables.data[1]->type == (B3_Tuple | 1));
    const char *bad[] = {
        "", "unrelated", "Opt Level: 2x\n", "Opt Level: 256\n", "Opt Level: 2\nb3  Pinned registers: [<none>]\n",
        "Opt Level: 2\nb3  Variables:\nb3      Int32 var10000001\n"
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        at = bad[i];
        CHECK(!B3Reader_read(p->arena, &at, &error));
    }
    at = "Opt Level: 2\nb3  Stack slots:\nb3      stack0: byteSize = 8, offsetFromFP = -8, kind = Locked\n";
    read = B3Reader_read(p->arena, &at, &error);
    CHECK(read && !*at && read->code->stackSlots.size == 1);
    at = "Opt Level: 2\nb3  Stack slots:\nb3      stack10000001: byteSize = 8, offsetFromFP = -8, kind = Locked\n";
    error = NULL;
    CHECK(!B3Reader_read(p->arena, &at, &error) && error && !strcmp(error, "a smaller slot number"));
}

static void multiEntry(B3Procedure *p)
{
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    B3BasicBlock *left = B3Procedure_addBlock(p, 1);
    B3BasicBlock *right = B3Procedure_addBlock(p, 1);
    p->numEntrypoints = 2;
    put(p, entry, B3Kind_make(B3_EntrySwitch), B3_Void, 0, 0, 0, 0);
    B3BasicBlock_setSuccessors(entry, (B3FrequentedBlock){ left, FrequencyClass_Normal }, (B3FrequentedBlock){ right, FrequencyClass_Normal });
    B3Value *vector = put(p, left, B3Kind_make(B3_Const128), B3_V128, 0, 0, 0, 0);
    ((B3ConstValue *)vector)->v128[0] = 23;
    ((B3ConstValue *)vector)->v128[1] = UINT64_MAX;
    B3Procedure_addFastConstant(p, vector);
    B3SIMDValue *lane = (B3SIMDValue *)put(p, left, B3Kind_make(B3_VectorExtractLane), B3_Int32, 1, vector, 0, 0);
    lane->lane = 1;
    lane->signMode = 2;
    lane->immediate = 15;
    put(p, left, B3Kind_make(B3_Return), B3_Void, 1, &lane->base, 0, 0);
    B3Value *index = put(p, right, B3Kind_make(B3_Const64), B3_Int64, 0, 0, 0, 0);
    B3WasmBoundsCheckValue *bounds = (B3WasmBoundsCheckValue *)put(p, right, B3Kind_make(B3_WasmBoundsCheck), B3_Void, 1, index, 0, 0);
    bounds->isMaximum = true;
    bounds->maximum = UINT64_MAX;
    bounds->offset = 42;
    B3WasmAddressValue *address = (B3WasmAddressValue *)put(p, right, B3Kind_make(B3_WasmAddress), B3_Int64, 1, index, 0, 0);
    address->pinned = argumentGPR0;
    put(p, right, B3Kind_make(B3_Return), B3_Void, 1, &address->base, 0, 0);
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    Text dump = { 0 }, again = { 0 };
    B3Procedure_dumpWith(p, true, append, &dump);
    const char *at = dump.data, *error = NULL;
    B3Procedure *read = B3Reader_read(p->arena, &at, &error);
    CHECK(read && !*at && read->numEntrypoints == 2);
    if (!read) {
        fprintf(stderr, "wanted %s at %s\n", error, at);
        return;
    }
    B3_validate(read, NULL);
    B3ValueKey key = B3Value_key(vector);
    CHECK(KeyMap_find(&read->fastConstants, B3ValueKey_hash(&key), &key));
    B3Procedure_dumpWith(read, true, append, &again);
    CHECK(!strcmp(dump.data, again.data));
    char *fast = strstr(dump.data, "Fast constants: Const128(");
    CHECK(fast);
    if (fast) {
        memcpy(fast + strlen("Fast constants: "), "Identity", 8);
        at = dump.data;
        CHECK(!B3Reader_read(p->arena, &at, &error) && !strcmp(error, "a constant opcode"));
    }
}

int main(void)
{
    Arena arena;
    Arena_begin(&arena);
    folding(B3Procedure_new(&arena));
    effects();
    graph(B3Procedure_new(&arena));
    reachability(B3Procedure_new(&arena));
    text(B3Procedure_new(&arena));
    multiEntry(B3Procedure_new(&arena));
    readerCases(B3Procedure_new(&arena));
    Arena_end(&arena);
    printf("%u checks, %u wrong\n", tried, wrong);
    return wrong != 0;
}
