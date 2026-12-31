/// Random procedures through each phase of the small phases of B3 and the macros of B3, alone and all in the order of B3Generate.cpp with those of the small optimizations of B3 between them. B3Random.c makes the ways between the blocks, memory and
/// calls; here comes in what these phases look for: floats in doubles, a Select with a constant in front of a Check, trees of one operation, constants that are near each other, additions beside
/// loads. Before and behind each phase the interpreter has to see the same on four inputs. Arguments: first seed, number. VERBOSE=1 prints everything, PHASE=name only that one.
#include "B3LoweringTest.h"
#include "B3LoweringTest.inc"
#include "B3Random.h"

enum { numInputs = 4, numKinds = 4 };
static uint32_t ran[numLoweringPhases], changed[numLoweringPhases], made[B3_NumOpcodes], gone[numLoweringPhases][B3_NumOpcodes];

typedef struct Sprinkler {
    B3Random random;
    B3Procedure *p;
    B3BasicBlock *block;
    Vector(B3Value *) known[numKinds];
    B3Value *bases[2];
    B3Variable *doubles[3];
    uint32_t number;
} Sprinkler;

static uint32_t below(Sprinkler *s, uint32_t n) { return B3Random_below(&s->random, n); }
static uint32_t kindOf(B3Type type) { return type - B3_Int32; }

static B3Value *put(Sprinkler *s, B3Value *v)
{
    B3BasicBlock_appendNonTerminal(s->p, s->block, v);
    if (v->type >= B3_Int32 && v->type <= B3_Double)
        Vector_append(s->p->arena, &s->known[kindOf(v->type)], v);
    made[v->kind.opcode]++;
    return v;
}

static B3Value *new(Sprinkler *s, B3Opcode o, B3Value *a, B3Value *b, B3Value *c) { return put(s, B3Procedure_addNew(s->p, B3Kind_make(o), NULL, a, b, c)); }

static B3Value *constant(Sprinkler *s, B3Type type)
{
    static const int64_t wholes[] = { 0, 1, -1, 2, 4, 7, 8, 24, 255, 4096, 0x12345678, -0x12345678, 0x7fffffff, INT32_MIN, 0x123456789a, -0x123456789a };
    static const double doubles[] = { 0, -0.0, 1, 0.5, 1.1, 2, 3, 1e10, 3.14159, 1e300, 16777217, -7.25 };
    if (type == B3_Int32 || type == B3_Int64)
        return put(s, B3Procedure_addIntConstant(s->p, NULL, type, wholes[below(s, 16)]));
    if (type == B3_Double)
        return put(s, B3Procedure_addDoubleConstant(s->p, NULL, doubles[below(s, 12)]));
    return put(s, B3Procedure_addFloatConstant(s->p, NULL, (float)doubles[below(s, 12)]));
}

static B3Value *pick(Sprinkler *s, B3Type type)
{
    typeof(s->known[0]) *list = &s->known[kindOf(type)];
    if (!list->size || !below(s, 5))
        return constant(s, type);
    uint32_t recent = list->size > 5 && below(s, 3) ? 5 : list->size;
    return list->data[list->size - 1 - below(s, recent)];
}

static B3Type anyWhole(Sprinkler *s) { return below(s, 2) ? B3_Int32 : B3_Int64; }

static void tree(Sprinkler *s)
{
    static const B3Opcode opcodes[] = { B3_Add, B3_Mul, B3_BitAnd, B3_BitOr, B3_BitXor };
    B3Opcode o = opcodes[below(s, 5)];
    B3Type type = anyWhole(s);
    B3Value *parts[14], *shared = pick(s, type);
    uint32_t size = 2 + below(s, 12), width = type == B3_Int32 ? 32 : 64;
    for (uint32_t i = 0; i < size; i++) {
        parts[i] = below(s, 3) ? pick(s, type) : shared;
        if (i + 1 < size && !below(s, 3)) {
            uint32_t by = below(s, width);
            parts[i] = new(s, B3_Shl, shared, put(s, B3Procedure_addInt32Constant(s->p, NULL, (int32_t)by)), NULL);
            parts[++i] = new(s, B3_ZShr, shared, put(s, B3Procedure_addInt32Constant(s->p, NULL, (int32_t)(below(s, 5) ? width - by : by))), NULL);
        }
    }
    while (size > 1) {
        uint32_t a = below(s, size), b = below(s, size);
        if (a == b)
            continue;
        parts[a] = new(s, o, parts[a], parts[b], NULL);
        parts[b] = parts[--size];
    }
    put(s, newObserver(s->p, ++s->number, 1, parts));
}

static B3Value *floating(Sprinkler *s)
{
    static const B3Opcode two[] = { B3_Add, B3_Sub, B3_Mul, B3_Div, B3_FMax, B3_FMin, B3_Mod }, one[] = { B3_Neg, B3_Abs, B3_Ceil, B3_Floor, B3_FTrunc, B3_Sqrt, B3_PurifyNaN };
    static const B3Opcode comparing[] = { B3_Equal, B3_NotEqual, B3_LessThan, B3_GreaterThan, B3_LessEqual, B3_GreaterEqual, B3_EqualOrUnordered };
    uint32_t which = below(s, 14);
    B3Type type = below(s, 4) ? B3_Double : B3_Float;
    if (which < 3)
        return new(s, two[below(s, 7)], pick(s, type), pick(s, type), NULL);
    if (which == 3)
        return new(s, one[below(s, 7)], pick(s, type), NULL, NULL);
    if (which < 6)
        return new(s, B3_FloatToDouble, pick(s, B3_Float), NULL, NULL);
    if (which < 9)
        return new(s, B3_DoubleToFloat, pick(s, B3_Double), NULL, NULL);
    if (which == 9)
        return new(s, B3_IToD, pick(s, anyWhole(s)), NULL, NULL);
    if (which == 10)
        return new(s, comparing[below(s, 7)], pick(s, type), pick(s, type), NULL);
    B3Variable *variable = s->doubles[below(s, 3)];
    bool isSet = which < 13;
    B3Value *child = isSet ? pick(s, B3_Double) : NULL;
    B3Value *v = B3Procedure_add(s->p, B3Kind_make(isSet ? B3_Set : B3_Get), isSet ? B3_Void : B3_Double, NULL, isSet, &child);
    ((B3VariableValue *)v)->variable = variable;
    return put(s, v);
}

static void selectAndCheck(Sprinkler *s)
{
    B3Type type = anyWhole(s);
    bool isFirst = below(s, 2);
    B3Value *x = pick(s, type), *fixed = constant(s, type), *test = pick(s, B3_Int32), *extra = below(s, 2) ? pick(s, type) : fixed;
    B3Value *v = new(s, B3_Select, test, isFirst ? fixed : x, isFirst ? x : fixed);
    for (uint32_t i = below(s, 7); i--;) {
        if (below(s, 6))
            v = new(s, below(s, 2) ? B3_Add : B3_BitXor, v, extra, NULL);
        else
            put(s, B3Procedure_add(s->p, B3Kind_make(B3_Fence), B3_Void, NULL, 0, NULL));
    }
    B3Value *fails = below(s, 2) ? new(s, B3_Equal, v, extra, NULL) : v;
    B3StackmapValue *check = (B3StackmapValue *)B3Procedure_add(s->p, B3Kind_make(B3_Check), B3_Void, NULL, 1, &fails);
    check->generatorData = (void *)(uintptr_t)++s->number;
    B3StackmapValue_append(s->p, check, v, B3ValueRep_make(B3ValueRep_ColdAny));
    put(s, &check->base);
}

static void nearConstants(Sprinkler *s)
{
    static const int64_t distances[] = { 0, 8, 16, 255, 256, 4000, 40000, 0x123456789 };
    if (below(s, 3)) {
        uint32_t offset = 4 * below(s, 14);
        int64_t distance = distances[below(s, 7)] * (below(s, 2) ? 1 : -1);
        bool isStore = below(s, 2);
        B3Value *value = isStore ? pick(s, B3_Int32) : NULL, *pointer = put(s, B3Procedure_addInt64Constant(s->p, NULL, B3InterpreterBase + (int64_t)offset - distance));
        B3MemoryValue *v = (B3MemoryValue *)B3Procedure_add(s->p, B3Kind_make(isStore ? B3_Store : B3_Load), isStore ? B3_Void : B3_Int32, NULL, isStore ? 2 : 1, (B3Value *const[]){ isStore ? value : pointer, pointer });
        v->offset = (int32_t)distance;
        v->range = (B3HeapRange){ offset, offset + 4 };
        if (!below(s, 6)) {
            v->fenceRange = v->range;
        }
        put(s, &v->base);
        return;
    }
    B3Type type = anyWhole(s);
    int64_t big = (int64_t)((uint64_t)distances[4 + below(s, 4)] * (below(s, 2) ? 1 : UINT64_MAX) * (type == B3_Int64 && !below(s, 3) ? UINT64_C(0x100000001) : 1));
    for (uint32_t i = 0; i < 2; i++) {
        B3Value *x = pick(s, type), *c = put(s, B3Procedure_addIntConstant(s->p, NULL, type, i ? (int64_t)(0 - (uint64_t)big) : big));
        new(s, below(s, 2) ? B3_Add : B3_Sub, x, c, NULL);
    }
}

static void besideMemory(Sprinkler *s)
{
    B3Value *base = s->bases[below(s, 2)];
    uint32_t start = base == s->bases[0] ? 0 : 8, distance = 4 * below(s, 8);
    B3Value *load = NULL;
    for (uint32_t i = 0; i < 2 + below(s, 3); i++) {
        if (below(s, 2)) {
            B3Value *address = new(s, B3_Add, base, put(s, B3Procedure_addInt64Constant(s->p, NULL, distance)), NULL);
            if (below(s, 3)) {
                load = B3Procedure_add(s->p, B3Kind_make(B3_Load), B3_Int32, NULL, 1, &address);
                ((B3MemoryValue *)load)->range = (B3HeapRange){ start + distance, start + distance + 4 };
                put(s, load);
            }
        } else {
            uint32_t offset = below(s, 2) ? distance : 0;
            load = B3Procedure_add(s->p, B3Kind_make(B3_Load), B3_Int32, NULL, 1, &base);
            ((B3MemoryValue *)load)->offset = (int32_t)offset;
            ((B3MemoryValue *)load)->range = (B3HeapRange){ start + offset, start + offset + 4 };
            put(s, load);
        }
    }
}

static void division(Sprinkler *s)
{
    B3Type type = anyWhole(s);
    put(s, B3Procedure_addNew(s->p, B3Kind_chill(below(s, 2) ? B3_Div : B3_Mod), NULL, pick(s, type), pick(s, type), NULL));
    new(s, B3_RotL, pick(s, type), pick(s, B3_Int32), NULL);
}

/// What Math.fround() makes: floats and constants, one or two operations on doubles, and back.
static void roundTrip(Sprinkler *s)
{
    static const B3Opcode two[] = { B3_Add, B3_Sub, B3_Mul, B3_Div }, one[] = { B3_Neg, B3_Abs, B3_Floor, B3_Sqrt };
    B3Value *f = new(s, B3_IToF, pick(s, B3_Int32), NULL, NULL), *d = new(s, B3_FloatToDouble, f, NULL, NULL);
    B3Value *other = below(s, 3) ? constant(s, B3_Double) : new(s, B3_FloatToDouble, pick(s, B3_Float), NULL, NULL);
    B3Value *seen[4] = { new(s, B3_Equal, d, other, NULL), new(s, B3_LessThan, d, other, NULL) };
    d = new(s, two[below(s, 4)], d, other, NULL);
    if (!below(s, 3))
        d = new(s, one[below(s, 4)], d, NULL, NULL);
    seen[2] = new(s, B3_PurifyNaN, new(s, B3_DoubleToFloat, d, NULL, NULL), NULL, NULL);
    B3Value *wide = new(s, B3_IToD, pick(s, anyWhole(s)), NULL, NULL);
    seen[3] = new(s, B3_DoubleToFloat, wide, NULL, NULL);
    put(s, newObserver(s->p, ++s->number, 4, seen));
}

static void observe(Sprinkler *s)
{
    B3Value *seen[numKinds];
    for (uint32_t i = 0; i < numKinds; i++) {
        seen[i] = pick(s, (B3Type)(B3_Int32 + i));
        if (i > 1)
            seen[i] = new(s, B3_PurifyNaN, seen[i], NULL, NULL);
    }
    put(s, newObserver(s->p, ++s->number, numKinds, seen));
}

static void sprinkle(B3Procedure *p, uint64_t seed)
{
    Sprinkler s = { .random = { seed * 77 }, .p = p, .number = 100000 };
    s.block = p->blocks.data[0];
    Vector_for(&s.block->values, i) {
        B3Value *v = s.block->values.data[i];
        if (v->kind.opcode == B3_ArgumentReg && ((B3ArgumentRegValue *)v)->reg < 2)
            s.bases[((B3ArgumentRegValue *)v)->reg] = v;
    }
    for (uint32_t i = 0; i < 3; i++)
        s.doubles[i] = B3Procedure_addVariable(p, B3_Double);
    Vector_for(&p->blocks, b) {
        s.block = p->blocks.data[b];
        if (!s.block)
            continue;
        for (uint32_t i = 0; i < numKinds; i++)
            s.known[i].size = 0;
        Vector_for(&s.block->values, i) {
            B3Value *v = s.block->values.data[i];
            if (v->type >= B3_Int32 && v->type <= B3_Double && i + 1 < s.block->values.size)
                Vector_append(p->arena, &s.known[kindOf(v->type)], v);
        }
        for (uint32_t i = 0; !b && i < 3; i++) {
            B3Value *c = constant(&s, B3_Double), *set = B3Procedure_add(p, B3Kind_make(B3_Set), B3_Void, NULL, 1, &c);
            ((B3VariableValue *)set)->variable = s.doubles[i];
            put(&s, set);
        }
        for (uint32_t n = below(&s, 5); n--;) {
            switch (below(&s, 7)) {
            case 0: tree(&s); break;
            case 1: for (uint32_t i = 2 + below(&s, 8); i--;) floating(&s); break;
            case 2: selectAndCheck(&s); break;
            case 3: nearConstants(&s); break;
            case 4: besideMemory(&s); break;
            case 5: division(&s); break;
            case 6: roundTrip(&s); break;
            }
            if (below(&s, 2))
                observe(&s);
        }
    }
}

/// Diamonds as arm64 likes them, and some that are almost so.
static B3Procedure *diamond(Arena *arena, uint64_t seed)
{
    B3Procedure *p = B3Procedure_new(arena);
    AirCode_new(p);
    B3BasicBlock *blocks[4];
    for (uint32_t i = 0; i < 4; i++)
        blocks[i] = B3Procedure_addBlock(p, 1);
    Sprinkler s = { .random = { seed * 131 }, .p = p, .number = 1, .block = blocks[0] };
    B3Value *a = B3BasicBlock_appendValue(p, blocks[0], B3Procedure_add(p, B3Kind_make(B3_ArgumentReg), B3_Double, NULL, 0, NULL));
    ((B3ArgumentRegValue *)a)->reg = firstFPRIndex;
    B3Value *whole = B3BasicBlock_appendValue(p, blocks[0], B3Procedure_add(p, B3Kind_make(B3_ArgumentReg), B3_Int64, NULL, 0, NULL));
    ((B3ArgumentRegValue *)whole)->reg = (Reg)2;
    B3Value *b = B3BasicBlock_appendNew(p, blocks[0], B3Kind_make(B3_IToD), NULL, whole, NULL, NULL), *values[] = { a, b };
    B3Value *test = B3BasicBlock_appendNew(p, blocks[0], B3Kind_make(B3_LessThan), NULL, a, b, NULL);
    B3BasicBlock_appendNew(p, blocks[0], B3Kind_make(B3_Branch), NULL, test, NULL, NULL);
    B3BasicBlock_setSuccessors(blocks[0], B3FrequentedBlock_normal(blocks[1]), below(&s, 8) ? B3FrequentedBlock_normal(blocks[2]) : B3FrequentedBlock_rare(blocks[2]));
    uint32_t numPhis = 1 + below(&s, 5) / 2;
    B3Value *phis[3];
    for (uint32_t i = 0; i < numPhis; i++)
        phis[i] = B3BasicBlock_appendValue(p, blocks[3], B3Procedure_add(p, B3Kind_make(B3_Phi), B3_Double, NULL, 0, NULL));
    for (uint32_t arm = 1; arm < 3; arm++) {
        static const B3Opcode opcodes[] = { B3_Neg, B3_Add, B3_Sub, B3_Neg, B3_Add, B3_Mul };
        B3Value *operation = NULL;
        if (below(&s, 3)) {
            B3Opcode o = opcodes[below(&s, 6)];
            operation = B3BasicBlock_appendNew(p, blocks[arm], B3Kind_make(o), NULL, values[below(&s, 2)], o == B3_Neg ? NULL : values[below(&s, 2)], NULL);
        }
        for (uint32_t i = 0; i < numPhis; i++)
            B3BasicBlock_appendValue(p, blocks[arm], B3Procedure_addUpsilon(p, NULL, operation && below(&s, 3) ? operation : values[below(&s, 2)], phis[arm == 1 ? i : numPhis - 1 - i]));
        B3BasicBlock_appendNew(p, blocks[arm], B3Kind_make(B3_Jump), NULL, NULL, NULL, NULL);
        B3BasicBlock_setSuccessor(blocks[arm], B3FrequentedBlock_normal(blocks[3]));
    }
    B3BasicBlock_appendValue(p, blocks[3], newObserver(p, 5, numPhis, phis));
    B3BasicBlock_appendNew(p, blocks[3], B3Kind_make(B3_Return), NULL, NULL, NULL, NULL);
    B3Procedure_resetReachability(p);
    return p;
}

static void toErrorOutput(void *data, const char *text) { fputs(text, data); }

static void runAll(B3Procedure *p, uint64_t seed, B3Run *runs, bool verbose)
{
    for (uint32_t i = 0; i < numInputs; i++) {
        uint8_t memory[B3Random_memorySize];
        B3Random_input(&runs[i], memory, seed * 16 + i);
        prepareRun(&runs[i]);
        runs[i].verbose = verbose;
        B3Interpreter_run(p, &runs[i]);
    }
}

static void count(const B3Procedure *p, uint32_t *counts, int32_t by)
{
    Vector_for(&p->values, i) {
        if (p->values.data[i])
            counts[p->values.data[i]->kind.opcode] += (uint32_t)by;
    }
}

static bool judge(B3Procedure *p, uint64_t seed, const char *name, const B3Run *before)
{
    B3Run after[numInputs];
    B3_validate(p, NULL);
    runAll(p, seed, after, getenv("VERBOSE"));
    for (uint32_t i = 0; i < numInputs; i++) {
        if (B3Run_isSame(&before[i], &after[i]))
            continue;
        printf("seed %llu, input %u, %s: %s at %s; %u events, then %u\n", (unsigned long long)seed, i, name, after[i].error ? after[i].error : "another trace",
            after[i].at ? B3Opcode_name(after[i].at->kind.opcode) : "-", before[i].numEvents, after[i].numEvents);
        return false;
    }
    return true;
}

static bool step(B3Procedure *p, uint64_t seed, LoweringPhase phase, const B3Run *before)
{
    bool verbose = getenv("VERBOSE");
    if (verbose)
        B3Procedure_dump(p, toErrorOutput, stderr);
    count(p, gone[phase], 1);
    changed[phase] += runLoweringPhase(p, phase);
    count(p, gone[phase], -1);
    ran[phase]++;
    if (verbose) {
        fprintf(stderr, "behind %s:\n", loweringPhaseNames[phase]);
        B3Procedure_dump(p, toErrorOutput, stderr);
    }
    const char *left = whatIsLeft(p, phase);
    if (left) {
        printf("seed %llu: %s left %s\n", (unsigned long long)seed, loweringPhaseNames[phase], left);
        return false;
    }
    return judge(p, seed, loweringPhaseNames[phase], before);
}

static B3Procedure *make(Arena *arena, uint64_t seed)
{
    if (seed % 8 == 7)
        return diamond(arena, seed);
    B3Procedure *p = B3Random_procedure(arena, seed);
    sprinkle(p, seed);
    B3_fixSSA(p);
    B3Procedure_resetValueOwners(p);
    return p;
}

static bool allInOrder(B3Procedure *p, uint64_t seed, const B3Run *before)
{
#define STEP(name) (B3_##name(p), judge(p, seed, #name " (all in order)", before))
    return step(p, seed, Phase_reduceDoubleToFloat, before) && step(p, seed, Phase_specializeSelect, before) && STEP(hoistLoopInvariantValues) && STEP(eliminateCommonSubexpressions)
        && STEP(eliminateDeadCode) && STEP(inferSwitches) && STEP(duplicateTails) && STEP(fixSSA) && STEP(foldPathConstants) && step(p, seed, Phase_lowerMacros, before)
        && step(p, seed, Phase_optimizeAssociativeExpressionTrees, before) && step(p, seed, Phase_lowerMacrosAfterOptimizations, before) && step(p, seed, Phase_legalizeMemoryOffsets, before)
        && step(p, seed, Phase_moveConstants, before) && step(p, seed, Phase_legalizeMemoryOffsets, before) && STEP(eliminateDeadCode);
}

static bool trySeed(uint64_t seed)
{
    B3Run before[numInputs];
    bool isRight = true;
    testHasRounding = seed & 1;
    testHasLSE = seed & 2;
    for (int32_t way = 0; way <= numLoweringPhases + 1 && isRight; way++) {
        if (way > 1 && getenv("PHASE") && strcmp(getenv("PHASE"), loweringPhaseNames[way - 2]))
            continue;
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = make(&arena, seed);
        if (!way) {
            B3_validate(p, NULL);
            runAll(p, seed, before, getenv("VERBOSE"));
            for (uint32_t i = 0; i < numInputs && isRight; i++) {
                if (before[i].error) {
                    printf("seed %llu: the generator: %s at %s\n", (unsigned long long)seed, before[i].error, B3Opcode_name(before[i].at->kind.opcode));
                    isRight = false;
                }
            }
        } else if (way == 1)
            isRight = getenv("PHASE") || allInOrder(p, seed, before);
        else
            isRight = step(p, seed, (LoweringPhase)(way - 2), before);
        B3Procedure_destroyDataSections(p);
        Arena_end(&arena);
    }
    return isRight;
}

int main(int argc, char **argv)
{
    uint64_t first = argc > 1 ? strtoull(argv[1], NULL, 0) : 1, seeds = argc > 2 ? strtoull(argv[2], NULL, 0) : 1500;
    uint32_t wrong = 0, limit = getenv("FIRST") ? 1 : 8;
    for (uint64_t seed = first; seed < first + seeds && wrong < limit; seed++)
        wrong += !trySeed(seed);
    for (uint32_t i = 0; i < numLoweringPhases; i++) {
        printf("%-34s ran %6u times, changed %6u;", loweringPhaseNames[i], ran[i], changed[i]);
        for (uint32_t o = 0; o < B3_NumOpcodes; o++) {
            if ((int32_t)gone[i][o] > 0 && o != B3_Nop && o != B3_Identity)
                printf(" %s -%u", B3Opcode_name((B3Opcode)o), gone[i][o]);
            else if ((int32_t)gone[i][o] < 0 && (o == B3_Select || o == B3_RotR || o == B3_IToF || o == B3_Load || o == B3_Branch || o == B3_CCall || o == B3_Sub || o == B3_FloatToDouble))
                printf(" %s +%u", B3Opcode_name((B3Opcode)o), 0 - gone[i][o]);
        }
        printf("\n");
    }
    printf("%llu seeds, %u wrong\n", (unsigned long long)seeds, wrong);
    return wrong != 0;
}
