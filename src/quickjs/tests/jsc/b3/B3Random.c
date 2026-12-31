/// The random procedures of B3Random.h.
#include "B3Random.h"

typedef enum PoolKind { PoolKind_Int32, PoolKind_Int64, PoolKind_Double, PoolKind_Float, PoolKind_Pointer, numPoolKinds } PoolKind;
/// For a pointer: its lowest and highest byte in memory, and the test without which it is none.
typedef struct Entry { B3Value *value, *guard; uint32_t low, high; } Entry;
typedef struct Pool { Vector(Entry) entries[numPoolKinds]; Vector(B3Value *) known; } Pool;

typedef struct Generator {
    B3Random random;
    B3Procedure *p;
    Pool *pools, *pool;
    B3BasicBlock *block;
    const Dominators *dominators;
    B3Variable *fuel;
    Vector(B3Variable *) variables;
    uint32_t number;
    bool fewCalls;
    /// A place that many accesses of the procedure share, in the width of `hotOpcode`.
    B3Value *subject;
    uint32_t hotPointer, hotOffset, hotStore;
} Generator;

static uint32_t below(Generator *g, uint32_t n) { return B3Random_below(&g->random, n); }
static bool oneIn(Generator *g, uint32_t n) { return !below(g, n); }

static B3Value *add(Generator *g, B3Kind kind, B3Type type, uint32_t count, B3Value *const *children)
{
    B3Value *v = B3Procedure_add(g->p, kind, type, NULL, count, children);
    B3BasicBlock_append(g->p, g->block, v);
    return v;
}

static B3Value *constant(Generator *g, B3Type type, int64_t x)
{
    B3Value *v = B3Procedure_addIntConstant(g->p, NULL, type, x);
    B3BasicBlock_append(g->p, g->block, v);
    return v;
}

static PoolKind kindOf(B3Type type)
{
    return type == B3_Int32 ? PoolKind_Int32 : type == B3_Int64 ? PoolKind_Int64 : type == B3_Double ? PoolKind_Double : PoolKind_Float;
}

static B3Value *remember(Generator *g, B3Value *v)
{
    if (v->type != B3_Void)
        Vector_append(g->p->arena, &g->pool->entries[kindOf(v->type)], (Entry){ .value = v });
    return v;
}

static B3Value *pick(Generator *g, B3Type type)
{
    typeof(g->pool->entries[0]) *entries = &g->pool->entries[kindOf(type)];
    if (!entries->size || oneIn(g, 6))
        return remember(g, constant(g, type, (int64_t)below(g, 6) - 1));
    uint32_t recent = entries->size > 6 && !oneIn(g, 3) ? 6 : entries->size;
    return entries->data[entries->size - 1 - below(g, recent)].value;
}

static B3Type anyType(Generator *g)
{
    static const B3Type types[] = { B3_Int32, B3_Int32, B3_Int32, B3_Int64, B3_Int64, B3_Double, B3_Float };
    return types[below(g, 7)];
}

static void addPointer(Generator *g, B3Value *v, uint32_t low, uint32_t high, B3Value *guard)
{
    Vector_append(g->p->arena, &g->pool->entries[PoolKind_Pointer], (Entry){ v, guard, low, high });
}

static void newPointer(Generator *g)
{
    const Entry *base = &g->pool->entries[PoolKind_Pointer].data[0];
    if (oneIn(g, 3)) {
        B3Value *test = pick(g, B3_Int32), *none = constant(g, B3_Int64, 0);
        const Entry *from = &g->pool->entries[PoolKind_Pointer].data[below(g, g->pool->entries[PoolKind_Pointer].size)];
        if (from->guard)
            return;
        uint32_t low = from->low, high = from->high;
        addPointer(g, add(g, B3Kind_make(B3_Select), B3_Int64, 3, (B3Value *const[]){ test, from->value, none }), low, high, test);
        return;
    }
    uint32_t shift = below(g, 3), mask = 1 + 2 * below(g, 2), offset = below(g, 5) * 4;
    if (oneIn(g, 5))
        offset = B3Random_immutableFrom;
    B3Value *index = add(g, B3Kind_make(B3_BitAnd), B3_Int32, 2, (B3Value *const[]){ pick(g, B3_Int32), constant(g, B3_Int32, mask) });
    B3Value *wide = add(g, B3Kind_make(B3_ZExt32), B3_Int64, 1, &index);
    B3Value *scaled = add(g, B3Kind_make(B3_Shl), B3_Int64, 2, (B3Value *const[]){ wide, constant(g, B3_Int32, shift) });
    B3Value *place = add(g, B3Kind_make(B3_Add), B3_Int64, 2, (B3Value *const[]){ base->value, scaled });
    B3Value *result = add(g, B3Kind_make(B3_Add), B3_Int64, 2, (B3Value *const[]){ place, constant(g, B3_Int64, offset) });
    addPointer(g, result, offset, offset + (mask << shift), NULL);
}

static bool isKnown(const Generator *g, const B3Value *test)
{
    Vector_for(&g->pool->known, i) {
        if (g->pool->known.data[i] == test)
            return true;
    }
    return false;
}

static void newAccess(Generator *g)
{
    static const uint32_t offsets[] = { 0, 0, 0, 0, 1, 2, 3, 4, 7, 8 };
    typeof(g->pool->entries[0]) *pointers = &g->pool->entries[PoolKind_Pointer];
    Entry pointer = pointers->data[oneIn(g, 2) ? below(g, pointers->size) : below(g, pointers->size < 4 ? pointers->size : 4)];
    static const B3Opcode opcodes[] = { B3_Load, B3_Load, B3_Load, B3_Store, B3_Store, B3_Store, B3_Load8Z, B3_Load8S, B3_Load16Z, B3_Load16S, B3_Store8, B3_Store8, B3_Store16,
        B3_AtomicXchgAdd, B3_AtomicStrongCAS };
    B3Opcode opcode = opcodes[below(g, 15)];
    if (B3Opcode_isAtomic(opcode) && !oneIn(g, 3))
        opcode = B3_Load;
    bool isHot = !oneIn(g, 3);
    if (isHot) {
        static const B3Opcode loads[3][2] = { { B3_Load, B3_Load }, { B3_Load8Z, B3_Load8S }, { B3_Load16Z, B3_Load16S } };
        static const B3Opcode stores[3] = { B3_Store, B3_Store8, B3_Store16 };
        pointer = pointers->data[g->hotPointer < 3 ? g->hotPointer : pointers->size - 1];
        opcode = oneIn(g, 2) ? stores[g->hotStore] : loads[g->hotStore][below(g, 2)];
    }
    bool isLoad = B3Opcode_isLoad(opcode), isStore = B3Opcode_isStore(opcode), isWide = opcode == B3_Load || opcode == B3_Store;
    B3Type type = isWide ? anyType(g) : B3_Int32;
    if (isHot && isWide)
        type = oneIn(g, 3) ? B3_Int64 : B3_Int32;
    uint32_t offset = isHot ? g->hotOffset : offsets[below(g, 10)];
    if (pointer.high + offset + 8 > (isLoad ? B3Random_memorySize : B3Random_immutableFrom))
        return;
    B3Kind kind = B3Kind_make(opcode);
    if (pointer.guard && !isKnown(g, pointer.guard)) {
        if (B3Opcode_isAtomic(opcode))
            return;
        kind.traps = 1;
    } else if (!B3Opcode_isAtomic(opcode) && oneIn(g, 20))
        kind.traps = 1;
    B3Value *children[3];
    uint32_t count = 0;
    if (!isLoad)
        children[count++] = pick(g, type);
    if (opcode == B3_AtomicStrongCAS)
        children[count++] = pick(g, type);
    children[count++] = pointer.value;
    B3MemoryValue *v = (B3MemoryValue *)add(g, kind, isStore ? B3_Void : type, count, children);
    v->offset = (int32_t)offset;
    v->range = (B3HeapRange){ pointer.low + offset, pointer.high + offset + (UINT64_C(1) << v->accessWidth) };
    if (!isHot && oneIn(g, 12))
        v->range = (B3HeapRange){ pointer.low, isLoad ? B3Random_memorySize : B3Random_immutableFrom };
    v->isImmutable = isLoad && v->range.begin >= B3Random_immutableFrom && !oneIn(g, 3);
    v->controlDependent = pointer.guard || oneIn(g, 2);
    if (B3Opcode_isAtomic(opcode))
        v->accessWidth = Width32;
    else if (B3Type_isInt(type) && oneIn(g, 25))
        v->fenceRange = v->range;
    remember(g, &v->base);
}

static B3HeapRange randomRange(Generator *g)
{
    if (oneIn(g, 3))
        return B3_HEAP_TOP;
    if (oneIn(g, 4))
        return B3_HEAP_BOTTOM;
    uint32_t begin = below(g, B3Random_immutableFrom - 8);
    return (B3HeapRange){ begin, begin + 1 + below(g, 8) };
}

static B3Effects randomEffects(Generator *g)
{
    if (oneIn(g, 3))
        return B3Effects_forCall();
    B3Effects e = { .reads = randomRange(g) };
    if (!oneIn(g, 3))
        e.writes = randomRange(g);
    e.controlDependent = oneIn(g, 2);
    e.readsPinned = oneIn(g, 4);
    e.writesPinned = oneIn(g, 6);
    e.fence = oneIn(g, 8);
    if (oneIn(g, 4)) {
        e.exitsSideways = true;
        e.reads = B3_HEAP_TOP;
    }
    return e;
}

static B3StackmapValue *newPatchpoint(Generator *g, B3Type type, B3Effects effects)
{
    B3PatchpointValue *v = (B3PatchpointValue *)add(g, B3Kind_make(B3_Patchpoint), type, 0, NULL);
    v->effects = effects;
    v->stackmap.generatorData = (void *)(uintptr_t)++g->number;
    v->stackmap.base.kind.isCloningForbidden = oneIn(g, 5);
    return &v->stackmap;
}

static void newCall(Generator *g)
{
    B3Type type = oneIn(g, 3) ? B3_Void : anyType(g);
    B3Effects effects = randomEffects(g);
    B3Value *a = pick(g, B3_Int64), *b = pick(g, anyType(g));
    if (oneIn(g, 3)) {
        B3StackmapValue *v = newPatchpoint(g, type, effects);
        B3StackmapValue_append(g->p, v, a, B3ValueRep_make(B3ValueRep_SomeRegister));
        B3StackmapValue_append(g->p, v, b, B3ValueRep_make(B3ValueRep_ColdAny));
        remember(g, &v->base);
        return;
    }
    B3Value *callee = constant(g, B3_Int64, ++g->number);
    B3CCallValue *v = (B3CCallValue *)add(g, B3Kind_make(B3_CCall), type, 3, (B3Value *const[]){ callee, a, b });
    v->effects = effects;
    remember(g, &v->base);
}

static void newCheck(Generator *g)
{
    B3Opcode opcode = oneIn(g, 3) ? B3_CheckAdd + below(g, 3) : B3_Check;
    B3Value *cold = pick(g, B3_Int32);
    B3StackmapValue *v;
    if (opcode == B3_Check) {
        B3Value *test = pick(g, B3_Int32), *zero = constant(g, B3_Int32, 0);
        Vector_for(&g->pool->entries[PoolKind_Pointer], i) {
            if (g->pool->entries[PoolKind_Pointer].data[i].guard && oneIn(g, 2))
                test = g->pool->entries[PoolKind_Pointer].data[i].guard;
        }
        B3Value *fails = add(g, B3Kind_make(B3_Equal), B3_Int32, 2, (B3Value *const[]){ test, zero });
        v = (B3StackmapValue *)add(g, B3Kind_make(B3_Check), B3_Void, 1, &fails);
        Vector_append(g->p->arena, &g->pool->known, test);
    } else {
        B3Type type = oneIn(g, 2) ? B3_Int32 : B3_Int64;
        v = (B3StackmapValue *)add(g, B3Kind_make(opcode), type, 2, (B3Value *const[]){ pick(g, type), pick(g, type) });
        remember(g, &v->base);
    }
    v->generatorData = (void *)(uintptr_t)++g->number;
    B3StackmapValue_append(g->p, v, cold, B3ValueRep_make(B3ValueRep_ColdAny));
}

static void newArithmetic(Generator *g)
{
    static const B3Opcode whole[] = { B3_Add, B3_Sub, B3_Mul, B3_BitAnd, B3_BitOr, B3_BitXor, B3_Div, B3_Mod, B3_Shl, B3_ZShr };
    static const B3Opcode comparing[] = { B3_Equal, B3_NotEqual, B3_LessThan, B3_GreaterThan, B3_LessEqual, B3_GreaterEqual };
    B3Type type = anyType(g);
    B3Value *a = pick(g, type), *b = pick(g, type);
    if (oneIn(g, 3))
        remember(g, add(g, B3Kind_make(comparing[below(g, 6)]), B3_Int32, 2, (B3Value *const[]){ a, b }));
    else if (oneIn(g, 8))
        remember(g, add(g, B3Kind_make(B3_Select), type, 3, (B3Value *const[]){ pick(g, B3_Int32), a, b }));
    else if (oneIn(g, 8) && B3Type_isInt(type))
        remember(g, add(g, B3Kind_make(type == B3_Int32 ? B3_ZExt32 : B3_Trunc), type == B3_Int32 ? B3_Int64 : B3_Int32, 1, &a));
    else {
        B3Kind kind = B3Kind_make(whole[below(g, B3Type_isInt(type) ? 10 : 3)]);
        if (kind.opcode == B3_Div || kind.opcode == B3_Mod)
            kind.isChill = 1;
        if (kind.opcode == B3_Shl || kind.opcode == B3_ZShr)
            b = pick(g, B3_Int32);
        remember(g, add(g, kind, type, 2, (B3Value *const[]){ a, b }));
    }
}

static void newVariableAccess(Generator *g)
{
    B3Variable *variable = g->variables.data[below(g, g->variables.size)];
    bool isSet = oneIn(g, 2);
    B3Value *child = isSet ? pick(g, variable->type) : NULL;
    B3Value *v = add(g, B3Kind_make(isSet ? B3_Set : B3_Get), isSet ? B3_Void : variable->type, isSet, &child);
    ((B3VariableValue *)v)->variable = variable;
    remember(g, v);
}

static void newValue(Generator *g)
{
    uint32_t which = below(g, 100);
    if (which < 40)
        newAccess(g);
    else if (which < 58)
        newArithmetic(g);
    else if (which < 78)
        newVariableAccess(g);
    else if (which < 85)
        newPointer(g);
    else if (which < 92 && !oneIn(g, g->fewCalls ? 8 : 2))
        return;
    else if (which < 96)
        newCheck(g);
    else if (which < 99)
        newCall(g);
    else
        add(g, B3Kind_make(B3_Fence), B3_Void, 0, NULL);
}

static void spendFuel(Generator *g, B3Value **isLeft)
{
    B3Value *get = add(g, B3Kind_make(B3_Get), B3_Int32, 0, NULL);
    ((B3VariableValue *)get)->variable = g->fuel;
    B3Value *less = add(g, B3Kind_make(B3_Sub), B3_Int32, 2, (B3Value *const[]){ get, constant(g, B3_Int32, 1) });
    B3Value *set = add(g, B3Kind_make(B3_Set), B3_Void, 1, &less);
    ((B3VariableValue *)set)->variable = g->fuel;
    *isLeft = add(g, B3Kind_make(B3_GreaterThan), B3_Int32, 2, (B3Value *const[]){ less, constant(g, B3_Int32, 0) });
}

/// The ways between the blocks, before anything is in them. Successors that lead back have only the one other successor, forwards, and take it when no fuel is left.
static void connect(Generator *g, uint32_t count)
{
    Vector_for(&g->p->blocks, b) {
        B3BasicBlock *block = g->p->blocks.data[b];
        uint32_t ahead = count - b - 1, shape = below(g, 12), distance = ahead > 4 && !oneIn(g, 4) ? 4 : ahead;
#define AHEAD() ((B3FrequentedBlock){ g->p->blocks.data[b + 1 + below(g, distance)], oneIn(g, 4) ? FrequencyClass_Rare : FrequencyClass_Normal })
        if (!ahead || (b && shape == 0 && b > 2))
            continue;
        if (shape < 4)
            B3BasicBlock_setSuccessor(block, AHEAD());
        else if (shape < 7 && b)
            B3BasicBlock_setSuccessors(block, (B3FrequentedBlock){ g->p->blocks.data[1 + below(g, b)], FrequencyClass_Normal }, AHEAD());
        else if (shape == 7) {
            for (uint32_t i = 1 + below(g, 4); i--;)
                B3BasicBlock_appendSuccessor(block, AHEAD());
        } else
            B3BasicBlock_setSuccessors(block, AHEAD(), AHEAD());
#undef AHEAD
    }
}

static void finish(Generator *g)
{
    B3BasicBlock *block = g->block;
    uint32_t count = block->successors.size;
    if (!count) {
        B3Value *result = pick(g, anyType(g));
        if (oneIn(g, 3)) {
            B3Effects effects = B3Effects_forCall();
            effects.terminal = true;
            B3StackmapValue_append(g->p, newPatchpoint(g, B3_Void, effects), result, B3ValueRep_make(B3ValueRep_WarmAny));
        } else
            add(g, B3Kind_make(B3_Return), B3_Void, 1, &result);
        return;
    }
    if (block->successors.data[0].block->index <= block->index) {
        B3Value *isLeft;
        spendFuel(g, &isLeft);
        if (oneIn(g, 2)) {
            B3Value *other = add(g, B3Kind_make(B3_NotEqual), B3_Int32, 2, (B3Value *const[]){ pick(g, B3_Int32), constant(g, B3_Int32, below(g, 3)) });
            isLeft = add(g, B3Kind_make(B3_BitAnd), B3_Int32, 2, (B3Value *const[]){ isLeft, other });
        }
        add(g, B3Kind_make(B3_Branch), B3_Void, 1, &isLeft);
        return;
    }
    if (count == 2 && oneIn(g, 8)) {
        B3Effects effects = B3Effects_forCall();
        effects.terminal = true;
        remember(g, &newPatchpoint(g, oneIn(g, 4) ? B3_Void : B3_Int64, effects)->base);
        return;
    }
    if (count == 1 && !oneIn(g, 6)) {
        add(g, B3Kind_make(B3_Jump), B3_Void, 0, NULL);
        return;
    }
    if (count == 2) {
        B3Value *test = oneIn(g, 2) ? g->subject : pick(g, B3_Int32);
        if (oneIn(g, 2))
            test = add(g, B3Kind_make(oneIn(g, 2) ? B3_Equal : B3_NotEqual), B3_Int32, 2, (B3Value *const[]){ test, constant(g, B3_Int32, below(g, 4)) });
        add(g, B3Kind_make(B3_Branch), B3_Void, 1, &test);
        return;
    }
    B3Value *subject = pick(g, oneIn(g, 3) ? B3_Int64 : B3_Int32);
    B3SwitchValue *v = (B3SwitchValue *)add(g, B3Kind_make(B3_Switch), B3_Void, 1, &subject);
    for (uint32_t i = 0; i + 1 < count; i++)
        Vector_append(g->p->arena, &v->values, (int64_t)i);
}

static void begin(Generator *g)
{
    B3Value *arguments[6];
    for (uint32_t i = 0; i < 6; i++) {
        bool isFloating = i == 5;
        arguments[i] = add(g, B3Kind_make(B3_ArgumentReg), isFloating ? B3_Double : B3_Int64, 0, NULL);
        ((B3ArgumentRegValue *)arguments[i])->reg = isFloating ? firstFPRIndex : (Reg)i;
    }
    addPointer(g, arguments[0], 0, 0, NULL);
    addPointer(g, arguments[1], 8, 8, NULL);
    B3Value *third = add(g, B3Kind_make(B3_Add), B3_Int64, 2, (B3Value *const[]){ arguments[0], constant(g, B3_Int64, 4) });
    addPointer(g, third, 4, 4, NULL);
    remember(g, arguments[2]);
    remember(g, arguments[5]);
    for (uint32_t i = 2; i < 5; i++)
        remember(g, add(g, B3Kind_make(B3_Trunc), B3_Int32, 1, &arguments[i]));
    g->subject = Vector_last(&g->pool->entries[PoolKind_Int32]).value;
    B3Value *fuel = constant(g, B3_Int32, 4 + below(g, 12));
    B3Value *set = add(g, B3Kind_make(B3_Set), B3_Void, 1, &fuel);
    ((B3VariableValue *)set)->variable = g->fuel;
}

static void inherit(Generator *g)
{
    uint32_t above = Dominators_idom(g->dominators, g->block->index);
    if (above == NoNode)
        return;
    const Pool *from = &g->pools[above];
    for (uint32_t k = 0; k < numPoolKinds; k++) {
        Vector_for(&from->entries[k], i)
            Vector_append(g->p->arena, &g->pool->entries[k], from->entries[k].data[i]);
    }
    Vector_for(&from->known, i)
        Vector_append(g->p->arena, &g->pool->known, from->known.data[i]);
    const B3BasicBlock *before = g->p->blocks.data[above];
    const B3Value *last = Vector_last(&before->values);
    if (last->kind.opcode == B3_Branch && before->successors.data[0].block == g->block && before->successors.data[1].block != g->block && g->block->predecessors.size == 1)
        Vector_append(g->p->arena, &g->pool->known, last->child[0]);
}

B3Procedure *B3Random_procedure(Arena *arena, uint64_t seed)
{
    Generator g = { .random = { seed }, .p = B3Procedure_new(arena) };
    AirCode_new(g.p);
    uint32_t count = 1 + below(&g, 12), size = 1 + below(&g, 12);
    g.fewCalls = !oneIn(&g, 3);
    g.hotPointer = below(&g, 4);
    g.hotOffset = below(&g, 3) * 4;
    g.hotStore = oneIn(&g, 2) ? 0 : 1 + below(&g, 2);
    for (uint32_t i = 0; i < count; i++)
        B3Procedure_addBlock(g.p, 1 + below(&g, 4));
    connect(&g, count);
    B3Value *nothing = NULL;
    Vector_for(&g.p->blocks, b) {
        g.block = g.p->blocks.data[b];
        nothing = B3Procedure_add(g.p, B3Kind_make(B3_Nop), B3_Void, NULL, 0, NULL);
        B3BasicBlock_append(g.p, g.block, nothing);
    }
    B3Procedure_resetReachability(g.p);
    g.dominators = B3Procedure_dominators(g.p);
    g.pools = Arena_allocate(arena, count * sizeof *g.pools);
    g.fuel = B3Procedure_addVariable(g.p, B3_Int32);
    for (uint32_t i = 2 + below(&g, 4); i--;)
        Vector_append(arena, &g.variables, B3Procedure_addVariable(g.p, anyType(&g)));
    GraphVisitList order = { 0 };
    Dominators_blocksInDominatorTreePreOrder(arena, g.dominators, DominatorTreeChildOrder_ReversePostOrder, &order);
    Vector_for(&order, i) {
        if (order.data[i].order != GraphVisitOrder_Pre)
            continue;
        g.block = g.p->blocks.data[order.data[i].node];
        g.pool = &g.pools[order.data[i].node];
        inherit(&g);
        if (!order.data[i].node)
            begin(&g);
        for (uint32_t n = below(&g, size + 1); n--;)
            newValue(&g);
        finish(&g);
    }
    B3Procedure_invalidateCFG(g.p);
    return g.p;
}

void B3Random_input(B3Run *run, uint8_t *memory, uint64_t seed)
{
    B3Random random = { seed };
    *run = (B3Run){ .memory = memory, .size = B3Random_memorySize, .immutableFrom = B3Random_immutableFrom, .maxSteps = 20000 };
    for (uint32_t i = 0; i < B3Random_memorySize; i++)
        memory[i] = (uint8_t)(B3Random_oneIn(&random, 3) ? B3Random_next(&random) : B3Random_below(&random, 3));
    run->arguments[0] = B3InterpreterBase;
    run->arguments[1] = B3InterpreterBase + 8;
    for (uint32_t i = 2; i < 5; i++)
        run->arguments[i] = B3Random_oneIn(&random, 4) ? B3Random_next(&random) : B3Random_below(&random, 5);
    double d = B3Random_below(&random, 5);
    memcpy(&run->arguments[firstFPRIndex], &d, sizeof d);
}
