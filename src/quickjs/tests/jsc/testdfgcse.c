/// The effects: the heaps, and both CSE phases. The judge of CSE is a small machine that runs a random graph before and after the phase: the same calls with the same arguments, the same
/// memory at the end. Two names of one object, calls that change everything, loops and births are in the graphs.
#include "testing.h"
#include "jsc/dfg/DFGEffects.h"
#include "dfg_phases.h"
#include "options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define P(p) ((uint64_t)(uintptr_t)(p))
enum { maxBlocks = 12, objects = 4096, slots = 4 };

bool canUseMegamorphicGetById(JSAtom uid) { return uid; }
bool canUseMegamorphicInById(JSAtom uid) { return uid; }
bool canUseMegamorphicPutById(JSAtom uid) { return uid; }
JSAtom CacheableIdentifier_uid(CacheableIdentifier i) { return (JSAtom)(i.bits >> 1); }

/// One frozen value for each value, as the real one gives it: CSE compares constants by their address.
DFGFrozenValue *DFGGraph_freeze(DFGGraph *g, JSValue v)
{
    Vector_for(&g->frozenValues, i) {
        if (g->frozenValues.data[i]->value == v)
            return g->frozenValues.data[i];
    }
    DFGFrozenValue *f = Arena_allocate(g->arena, sizeof *f);
    *f = (DFGFrozenValue){ .value = v };
    Vector_append(g->arena, &g->frozenValues, f);
    if (JSValue_isInt32(v))
        Vector_append(g->arena, &g->uint32ValuesInUse, (uint32_t)JSValue_asInt32(v));
    return f;
}

static const DFGNodeOrigin origin = { { NULL, 7 << 2 }, { NULL, 7 << 2 }, true, false };
static uint64_t seedOf(uint64_t *state)
{
    *state ^= *state << 13, *state ^= *state >> 7, *state ^= *state << 17;
    return *state >> 11;
}

typedef struct World {
    Arena arena;
    DFGGraph g;
    uint64_t seed;
    uint32_t blocks;
    DFGBasicBlock *b[maxBlocks];
    bool dominates[maxBlocks][maxBlocks];
    /// By block: nodes that are a number, and nodes that are an object.
    struct { DFGNode *data[256]; uint32_t size; } numbers[maxBlocks], bases[maxBlocks];
    WriteBarrier globals[2];
    DFGStorageAccessData fields[2];
    DFGVariableAccessData variables[3];
    uint32_t edges[maxBlocks][2];
    uint32_t edgeCount[maxBlocks];
} World;

static uint32_t roll(World *w, uint32_t n) { return (uint32_t)(seedOf(&w->seed) % n); }
static DFGEdge as(DFGNode *n, DFGUseKind kind) { return DFGEdge_make(n, kind); }
static DFGNode *put(World *w, uint32_t block, DFGNodeType op, uint64_t info, DFGEdge a, DFGEdge b, DFGEdge c) { return DFGBasicBlock_appendNode(&w->g, w->b[block], op, origin, info, 0, a, b, c); }
static DFGNode *putMany(World *w, uint32_t block, DFGNodeType op, uint64_t info, uint32_t count, const DFGEdge *edges)
{
    uint32_t first = w->g.varArgChildren.size;
    for (uint32_t i = 0; i < count; i++)
        Vector_append(&w->arena, &w->g.varArgChildren, edges[i]);
    DFGNode *node = DFGGraph_addVarArgNode(&w->g, op, origin, info, 0, first, count);
    DFGBasicBlock_append(&w->g, w->b[block], node);
    return node;
}

static uint32_t anyDominator(World *w, uint32_t block)
{
    for (;;) {
        uint32_t d = roll(w, w->blocks);
        if (w->b[d] && w->dominates[d][block] && (w->g.form == DFG_SSA || d == block))
            return d;
    }
}
static DFGNode *anyNumber(World *w, uint32_t block)
{
    for (int i = 0; i < 50; i++) {
        uint32_t d = anyDominator(w, block);
        if (w->numbers[d].size)
            return w->numbers[d].data[w->numbers[d].size - 1 - roll(w, w->numbers[d].size < 12 ? w->numbers[d].size : 12)];
    }
    return w->numbers[block].size ? w->numbers[block].data[0] : NULL;
}
static DFGNode *anyBase(World *w, uint32_t block)
{
    for (;;) {
        uint32_t d = anyDominator(w, block);
        if (w->bases[d].size)
            return w->bases[d].data[roll(w, w->bases[d].size)];
    }
}
static void note(World *w, uint32_t block, DFGNode *n, bool isBase)
{
    if (isBase)
        w->bases[block].data[w->bases[block].size++] = n;
    else if (w->numbers[block].size < 256)
        w->numbers[block].data[w->numbers[block].size++] = n;
}
static DFGNode *constant(World *w, uint32_t block, int32_t v) { return put(w, block, DFG_JSConstant, P(DFGGraph_freeze(&w->g, JSValue_fromInt32(v))), DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE); }

static void addRandomNode(World *w, uint32_t block)
{
    DFGNode *a = anyNumber(w, block), *b = anyNumber(w, block), *base = anyBase(w, block), *n = NULL;
    uint32_t k = roll(w, 2);
    DFGArrayMode mode = { .type = Array_Int32, .arrayClass = Array_IsArray, .speculation = Array_InBounds };
    switch (roll(w, w->g.form == DFG_SSA ? 26 : 29)) {
    case 0: case 1: case 2:
        n = constant(w, block, (int32_t)roll(w, slots));
        break;
    case 3: case 4: case 5:
        n = put(w, block, roll(w, 2) ? DFG_ArithAdd : DFG_ArithSub, ArithMode_Unchecked, as(a, Int32Use), as(b, Int32Use), DFG_NO_EDGE);
        break;
    case 6: case 7:
        n = put(w, block, DFG_ArithBitXor, 0, as(a, Int32Use), as(b, Int32Use), DFG_NO_EDGE);
        break;
    case 8: case 9: case 10:
        n = put(w, block, DFG_GetClosureVar, k, as(base, KnownCellUse), DFG_NO_EDGE, DFG_NO_EDGE);
        break;
    case 11:
        put(w, block, DFG_PutClosureVar, k, as(base, KnownCellUse), as(a, UntypedUse), DFG_NO_EDGE);
        break;
    case 12: case 13:
        n = put(w, block, DFG_GetByOffset, P(&w->fields[k]), as(base, KnownCellUse), as(base, KnownCellUse), DFG_NO_EDGE);
        break;
    case 14:
        put(w, block, DFG_PutByOffset, P(&w->fields[k]), as(base, KnownCellUse), as(base, KnownCellUse), as(a, UntypedUse));
        break;
    case 15: case 16:
        n = put(w, block, DFG_GetGlobalVar, P(&w->globals[k]), DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        break;
    case 17:
        put(w, block, DFG_PutGlobalVariable, P(&w->globals[k]), as(base, KnownCellUse), as(a, UntypedUse), DFG_NO_EDGE);
        break;
    case 18: case 19: case 20:
        n = putMany(w, block, DFG_GetByVal, 0, 3, (DFGEdge[]){ as(base, KnownCellUse), as(a, Int32Use), as(base, KnownCellUse) });
        DFGNode_setArrayMode(n, mode);
        break;
    case 21: {
        DFGNode *store = putMany(w, block, DFG_PutByVal, 0, 4, (DFGEdge[]){ as(base, KnownCellUse), as(a, Int32Use), as(b, Int32Use), as(base, KnownCellUse) });
        DFGNode_setArrayMode(store, mode);
        break;
    }
    case 22:
        if (roll(w, 4))
            return;
        n = putMany(w, block, DFG_Call, 0, 2, (DFGEdge[]){ as(a, UntypedUse), as(b, UntypedUse) });
        break;
    case 23:
        if (w->bases[block].size == 256)
            return;
        note(w, block, putMany(w, block, DFG_NewArray, 0, slots, (DFGEdge[]){ as(a, Int32Use), as(b, Int32Use), as(a, Int32Use), as(anyNumber(w, block), Int32Use) }), true);
        w->bases[block].data[w->bases[block].size - 1]->opInfo = IsArray | Int32Shape;
        return;
    case 24:
        n = put(w, block, DFG_GetArrayLength, 0, as(base, KnownCellUse), DFG_NO_EDGE, DFG_NO_EDGE);
        DFGNode_setArrayMode(n, mode);
        break;
    case 25:
        n = put(w, block, DFG_Identity, 0, as(a, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
        break;
    case 26: case 27:
        n = put(w, block, DFG_GetLocal, P(&w->variables[k]), DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        break;
    default:
        put(w, block, DFG_SetLocal, P(&w->variables[k]), as(a, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
        break;
    }
    if (n)
        note(w, block, n, false);
}

static bool reaches(const World *w, uint32_t to, uint32_t without)
{
    bool seen[maxBlocks] = { false };
    uint32_t stack[maxBlocks], size = 0;
    if (without == 0)
        return false;
    stack[size++] = 0;
    seen[0] = true;
    while (size) {
        uint32_t b = stack[--size];
        if (b == to)
            return true;
        for (uint32_t i = 0; i < w->edgeCount[b]; i++) {
            uint32_t next = w->edges[b][i];
            if (!seen[next] && next != without)
                seen[next] = true, stack[size++] = next;
        }
    }
    return false;
}

static World *build(uint64_t seed, DFGGraphForm form, uint32_t nodesPerBlock)
{
    World *w = calloc(1, sizeof *w);
    w->seed = seed * UINT64_C(0x9e3779b97f4a7c15) + 1;
    Arena_begin(&w->arena);
    DFGGraph_init(&w->g, &w->arena);
    w->g.form = form;
    w->g.planStage = DFG_AfterFixup;
    w->g.fixpointState = DFG_FixpointNotConverged;
    w->g.operands = (DFGOperandCounts){ 1, 2, 0 };
    for (uint32_t i = 0; i < 2; i++) {
        w->fields[i] = (DFGStorageAccessData){ (PropertyOffset)i, i };
        w->variables[i] = (DFGVariableAccessData){ .operand = { DFG_OPERAND_LOCAL, (int32_t)i } };
    }
    w->blocks = 1 + roll(w, maxBlocks - 1);
    for (uint32_t i = 0; i < w->blocks; i++) {
        w->edgeCount[i] = w->blocks == 1 ? 0 : roll(w, 5) ? 1 + roll(w, 2) : 0;
        for (uint32_t k = 0; k < w->edgeCount[i]; k++)
            w->edges[i][k] = 1 + roll(w, w->blocks - 1);
        if (w->edgeCount[i] == 2 && w->edges[i][0] == w->edges[i][1])
            w->edgeCount[i] = 1;
    }
    uint32_t order[maxBlocks], above[maxBlocks], count = 0;
    for (uint32_t b = 0; b < w->blocks; b++) {
        if (!reaches(w, b, UINT32_MAX)) {
            Vector_append(&w->arena, &w->g.blocks, NULL);
            continue;
        }
        w->b[b] = DFGBasicBlock_new(&w->g, b << 2, 1);
        w->b[b]->index = b;
        w->b[b]->isReachable = true;
        Vector_append(&w->arena, &w->g.blocks, w->b[b]);
        above[b] = 0;
        for (uint32_t a = 0; a < w->blocks; a++) {
            w->dominates[a][b] = a == b || !reaches(w, b, a);
            above[b] += w->dominates[a][b];
        }
        order[count++] = b;
    }
    Vector_append(&w->arena, &w->g.roots, w->b[0]);
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t k = i + 1; k < count; k++) {
            if (above[order[k]] < above[order[i]]) {
                uint32_t t = order[i];
                order[i] = order[k], order[k] = t;
            }
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t b = order[i];
        for (uint32_t k = 0; k < w->edgeCount[b]; k++)
            Vector_append(&w->arena, &w->b[w->edges[b][k]]->predecessors, w->b[b]);
        if (!b || form != DFG_SSA) {
            note(w, b, put(w, b, DFG_GetCallee, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE), true);
            note(w, b, put(w, b, DFG_GetGlobalThis, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE), true);
        }
        note(w, b, constant(w, b, (int32_t)roll(w, slots)), false);
        for (uint32_t n = roll(w, nodesPerBlock); n--;)
            addRandomNode(w, b);
        DFGNode *last = anyNumber(w, b);
        if (!w->edgeCount[b])
            put(w, b, DFG_Return, 0, as(last, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
        else if (w->edgeCount[b] == 1)
            put(w, b, DFG_Jump, P(w->b[w->edges[b][0]]), DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        else {
            DFGBranchData *data = Arena_allocate(&w->arena, sizeof *data);
            *data = (DFGBranchData){ .taken = { .block = w->b[w->edges[b][0]] }, .notTaken = { .block = w->b[w->edges[b][1]] } };
            put(w, b, DFG_Branch, P(data), as(last, Int32Use), DFG_NO_EDGE, DFG_NO_EDGE);
        }
    }
    return w;
}

/// The machine. An object is its number; two names of the first one are GetCallee and GetGlobalThis. A call writes down its arguments and changes everything that the graph can see.
typedef struct Machine {
    uint32_t closure[objects][2], field[objects][2], element[objects][slots], global[2], local[2];
    uint32_t born, traceSize, steps;
    int32_t trace[4096];
    int32_t *values;
} Machine;

static int32_t valueOf(const Machine *m, DFGEdge e) { return m->values[DFGEdge_node(e)->index]; }
static void trace(Machine *m, int32_t v)
{
    if (m->traceSize < 4096)
        m->trace[m->traceSize++] = v;
}

static Machine *run(World *w)
{
    Machine *m = calloc(1, sizeof *m);
    m->values = calloc(w->g.nodes.size + 1, sizeof *m->values);
    m->born = 1;
    for (int i = 0; i < 2; i++)
        m->closure[0][i] = 3 + i, m->field[0][i] = 5 + i, m->global[i] = 7 + i, m->local[i] = 9 + i;
    for (int i = 0; i < slots; i++)
        m->element[0][i] = 11 + i;
    DFGBasicBlock *block = w->b[0];
    for (uint32_t steps = 0; block && steps < 200; steps++) {
        DFGBasicBlock *next = NULL;
        Vector_for(&block->nodes, i) {
            const DFGNode *n = block->nodes.data[i];
            uint32_t count;
            const DFGEdge *c = DFGGraph_children(&w->g, (DFGNode *)n, &count);
            int32_t *to = &m->values[n->index];
            int32_t field = n->op == DFG_GetByOffset || n->op == DFG_PutByOffset ? DFGNode_storageAccessData(n)->offset : 0;
            int32_t global = n->op == DFG_GetGlobalVar || n->op == DFG_PutGlobalVariable ? (int32_t)(DFGNode_variablePointer(n) - w->globals) : 0;
            switch ((uint32_t)n->op) {
            case DFG_JSConstant: *to = JSValue_asInt32(DFGNode_constant(n)->value); break;
            case DFG_ArithAdd: *to = (int32_t)((uint32_t)valueOf(m, c[0]) + (uint32_t)valueOf(m, c[1])); break;
            case DFG_ArithSub: *to = (int32_t)((uint32_t)valueOf(m, c[0]) - (uint32_t)valueOf(m, c[1])); break;
            case DFG_ArithBitXor: *to = valueOf(m, c[0]) ^ valueOf(m, c[1]); break;
            case DFG_GetCallee: case DFG_GetGlobalThis: *to = 0; break;
            case DFG_Identity: *to = valueOf(m, c[0]); break;
            case DFG_GetClosureVar: *to = (int32_t)m->closure[valueOf(m, c[0])][n->opInfo]; break;
            case DFG_PutClosureVar: m->closure[valueOf(m, c[0])][n->opInfo] = (uint32_t)valueOf(m, c[1]); break;
            case DFG_GetByOffset: *to = (int32_t)m->field[valueOf(m, c[1])][field]; break;
            case DFG_PutByOffset: m->field[valueOf(m, c[1])][field] = (uint32_t)valueOf(m, c[2]); break;
            case DFG_GetGlobalVar: *to = (int32_t)m->global[global]; break;
            case DFG_PutGlobalVariable: m->global[global] = (uint32_t)valueOf(m, c[1]); break;
            case DFG_GetByVal: *to = (int32_t)m->element[valueOf(m, c[0])][valueOf(m, c[1]) & (slots - 1)]; break;
            case DFG_PutByVal: case DFG_PutByValDirectResolved: m->element[valueOf(m, c[0])][valueOf(m, c[1]) & (slots - 1)] = (uint32_t)valueOf(m, c[2]); break;
            case DFG_GetArrayLength: *to = slots; break;
            case DFG_GetLocal: *to = (int32_t)m->local[DFGNode_variableAccessData(n)->operand.value]; break;
            case DFG_SetLocal: m->local[DFGNode_variableAccessData(n)->operand.value] = (uint32_t)valueOf(m, c[0]); break;
            case DFG_NewArray:
                *to = (int32_t)m->born;
                if (m->born + 1 == objects)
                    return m;
                for (int k = 0; k < slots; k++)
                    m->element[m->born][k] = valueOf(m, c[k]);
                m->born++;
                break;
            case DFG_Call:
                trace(m, valueOf(m, c[0]));
                trace(m, valueOf(m, c[1]));
                for (uint32_t o = 0; o < m->born; o++) {
                    for (int k = 0; k < 2; k++)
                        m->closure[o][k] += 101 + m->traceSize, m->field[o][k] += 203;
                    for (int k = 0; k < slots; k++)
                        m->element[o][k] ^= 0x155;
                }
                m->global[0] += 17, m->global[1] += 19;
                *to = (int32_t)(m->traceSize * 1000);
                break;
            case DFG_Return: trace(m, valueOf(m, c[0])); break;
            case DFG_Jump: next = DFGNode_targetBlock(n); break;
            case DFG_Branch: next = valueOf(m, c[0]) & 1 ? DFGNode_branchData(n)->taken.block : DFGNode_branchData(n)->notTaken.block; break;
            case DFG_Check: case DFG_CheckVarargs: case DFG_Phantom: break;
            default: Test_fail(__FILE__, __LINE__, "a node that the machine does not know");
            }
        }
        block = next;
    }
    return m;
}

static uint32_t countNodes(const World *w, uint32_t *resolved)
{
    uint32_t live = 0;
    for (uint32_t b = 0; b < w->blocks; b++) {
        if (!w->b[b])
            continue;
        Vector_for(&w->b[b]->nodes, i) {
            uint16_t op = w->b[b]->nodes.data[i]->op;
            live += op != DFG_Check && op != DFG_CheckVarargs && op != DFG_JSConstant && op != DFG_Identity;
            *resolved += op == DFG_PutByValDirectResolved;
        }
    }
    return live;
}

typedef struct CSECase { DFGGraphForm form; uint32_t nodesPerBlock, seeds, goneInHundred; } CSECase;

static void sameProgram(void *a, void *b)
{
    const CSECase *what = a;
    (void)b;
    uint32_t before = 0, after = 0, resolved = 0;
    for (uint32_t seed = 1; seed <= what->seeds; seed++) {
        World *w = build(seed, what->form, what->nodesPerBlock);
        uint32_t none = 0;
        before += countNodes(w, &none);
        Machine *first = run(w);
        if (what->form == DFG_SSA)
            DFG_performGlobalCSE(&w->g);
        else
            DFG_performLocalCSE(&w->g);
        Machine *second = run(w);
        after += countNodes(w, &resolved);
        bool same = first->traceSize == second->traceSize && first->born == second->born && !memcmp(first->trace, second->trace, sizeof first->trace)
            && !memcmp(first->closure, second->closure, sizeof first->closure) && !memcmp(first->field, second->field, sizeof first->field)
            && !memcmp(first->element, second->element, sizeof first->element) && !memcmp(first->global, second->global, sizeof first->global) && !memcmp(first->local, second->local, sizeof first->local);
        if (!same)
            fprintf(stderr, "seed %u: another program\n", seed);
        CHECK(same);
        free(first->values), free(second->values), free(first), free(second);
        Arena_end(&w->arena);
        free(w);
        if (!same)
            return;
    }
    fprintf(stderr, "form %u, up to %u nodes a block: %u nodes before, %u after, %u stores resolved\n", what->form, what->nodesPerBlock, before, after, resolved);
    CHECK(after * 100 < before * (100 - what->goneInHundred));
    CHECK(what->form == DFG_SSA || resolved);
}

static DFGAbstractHeap heapNumber(uint32_t i)
{
    DFGAbstractHeapKind kind = 1 + i / 3 % (DFG_ABSTRACT_HEAP_COUNT - 1);
    bool mustBeTop = kind == AbstractHeap_World || kind == AbstractHeap_Heap || kind == AbstractHeap_SideState;
    return (DFGAbstractHeap){ (uint8_t)kind, mustBeTop || i % 3 == 0, mustBeTop || i % 3 == 0 ? 0 : i % 3 };
}

/// Written down from the comment at the head of DFGAbstractHeap.h: heaps overlap if one holds the other.
static bool holds(DFGAbstractHeap a, DFGAbstractHeap b)
{
    if (a.kind == b.kind)
        return a.isTop || (!b.isTop && a.payload == b.payload);
    if (a.kind == AbstractHeap_World)
        return true;
    if (a.kind == AbstractHeap_Heap)
        return b.kind != AbstractHeap_World && b.kind != AbstractHeap_Stack && b.kind != AbstractHeap_SideState;
    bool isIndexed = (b.kind >= AbstractHeap_IndexedInt32Properties && b.kind <= AbstractHeap_TypedArrayProperties);
    return a.kind == AbstractHeap_IndexedProperties && a.isTop && isIndexed;
}

static void heapsOverlap(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    Arena_begin(&arena);
    DFGHeapLocation xTop = { .kind = DFG_IndexedPropertyJSLoc, .heap = { AbstractHeap_IndexedContiguousProperties, true, 0 } };
    DFGHeapLocation yTop = xTop;
    yTop.heap.payload = 17;
    CHECK(DFGHeapLocation_equal(&xTop, &yTop));
    CHECK(DFGHeapLocation_hash(&xTop) == DFGHeapLocation_hash(&yTop));
    DFGClobberSet allElements = { 0 };
    DFGClobberSet_add(&arena, &allElements, (DFGAbstractHeap){ 0 });
    CHECK(!DFGClobberSet_overlaps(&allElements, (DFGAbstractHeap){ 0 }));
    DFGClobberSet_add(&arena, &allElements, yTop.heap);
    CHECK(DFGClobberSet_overlaps(&allElements, xTop.heap));
    enum { count = (DFG_ABSTRACT_HEAP_COUNT - 1) * 3 };
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t k = 0; k < count; k++) {
            DFGAbstractHeap x = heapNumber(i), y = heapNumber(k);
            CHECK(DFGAbstractHeap_overlaps(x, y) == (holds(x, y) || holds(y, x)));
        }
    }
    uint64_t seed = 4711;
    for (int round = 0; round < 400; round++) {
        DFGClobberSet set = { 0 }, other = { 0 };
        DFGAbstractHeap in[6];
        uint32_t size = (uint32_t)(seedOf(&seed) % 6);
        for (uint32_t i = 0; i < size; i++) {
            in[i] = heapNumber((uint32_t)(seedOf(&seed) % count));
            DFGClobberSet_add(&arena, i & 1 ? &set : &other, in[i]);
        }
        DFGClobberSet_addAll(&arena, &set, &other);
        for (uint32_t k = 0; k < count; k++) {
            bool expected = false;
            for (uint32_t i = 0; i < size; i++)
                expected |= holds(in[i], heapNumber(k)) || holds(heapNumber(k), in[i]);
            CHECK(DFGClobberSet_overlaps(&set, heapNumber(k)) == expected);
        }
    }
    Arena_end(&arena);
}

static void pureVarargs(void *a, void *b)
{
    (void)a, (void)b;
    DFGNode x = { 0 }, y = { 0 };
    DFGEdge left[] = { as(&x, Int32Use), as(&y, Int32Use) };
    DFGEdge right[] = { left[0], left[0] };
    DFGGraph g = { .varArgChildren = { .data = left, .size = 2 } };
    DFGGraph h = { .varArgChildren = { .data = right, .size = 2 } };
    DFGPureValue v = { .op = DFG_ArithMin, .children.list.count = 2, .graph = &g };
    DFGPureValue w = v;
    w.graph = &h;
    CHECK(!DFGPureValue_equal(&v, &w));
    CHECK(!DFGPureValue_equal(&w, &v));
    right[1] = DFGEdge_withProofStatus(left[1], true);
    CHECK(DFGPureValue_equal(&v, &w));
    CHECK(DFGPureValue_hash(&v) == DFGPureValue_hash(&w));
}

static void countDefinition(void *data, DFGOperand operand, DFGLazyNode value)
{
    (void)operand, (void)value;
    ++*(unsigned *)data;
}

static void frameBounds(void *a, void *b)
{
    (void)a, (void)b;
    DFGGraph g = { .operands.locals = 1 };
    DFGStackAccessData access = { .operand = { DFG_OPERAND_LOCAL, 1 } };
    DFGNode node = { .op = DFG_GetStack, .opInfo = P(&access) };
    unsigned count = 0;
    DFGLocalClobberizeVisitor visitor = { .data = &count, .def = countDefinition };
    DFG_preciseLocalClobberize(&g, &node, &visitor);
    CHECK(!count);
    access.operand.value = 0;
    DFG_preciseLocalClobberize(&g, &node, &visitor);
    CHECK(count == 1);
    g.operands.tmps = 1;
    access.operand = (DFGOperand){ DFG_OPERAND_TMP, 1 };
    DFG_preciseLocalClobberize(&g, &node, &visitor);
    CHECK(count == 1);
    access.operand.value = 0;
    DFG_preciseLocalClobberize(&g, &node, &visitor);
    CHECK(count == 2);
}

static void symbolComparison(void *a, void *b)
{
    (void)a, (void)b;
    DFGGraph g = { 0 };
    DFGNode x = { 0 }, y = { 0 };
    DFGNode node = { .children.child = { DFGEdge_withProofStatus(as(&x, SymbolUse), true), DFGEdge_withProofStatus(as(&y, SymbolUse), true) } };
    DFGNodeType ops[] = { DFG_CompareEq, DFG_CompareStrictEq, DFG_CompareLess, DFG_CompareLessEq, DFG_CompareGreater, DFG_CompareGreaterEq };
    for (unsigned i = 0; i < sizeof ops / sizeof *ops; i++) {
        node.op = ops[i];
        CHECK((DFG_mayExit(&g, &node) == DFG_DoesNotExit) == (i < 2));
    }
}

static void gcEffects(void *a, void *b)
{
    (void)a, (void)b;
    DFGNode x = { 0 }, key = { 0 };
    DFGEdge edges[] = { as(&x, WeakMapObjectUse), as(&key, ObjectUse), as(&x, UntypedUse), as(&key, Int32Use) };
    DFGGraph g = { .varArgChildren = { .data = edges, .size = 4 }, .planStage = DFG_AfterFixup };
    DFGNode lookup = { .op = DFG_MapGet, .children.child = { as(&x, MapObjectUse), as(&key, UntypedUse), as(&x, Int32Use) } };
    CHECK(DFG_doesGC(&g, &lookup));
    lookup.children.child[0] = as(&x, SetObjectUse);
    CHECK(DFG_doesGC(&g, &lookup));
    DFGNode map = { .children.list.count = 4 };
    DFGNode_setOpAndDefaultFlags(&map, DFG_WeakMapSet);
    CHECK(DFG_doesGC(&g, &map));
    DFGNode set = { .op = DFG_WeakSetAdd, .children.child = { as(&x, WeakSetObjectUse), as(&key, ObjectUse) } };
    CHECK(DFG_doesGC(&g, &set));
    DFGFrozenValue v = { .value = JSValue_fromInt32(65) };
    DFGNode ch = { .op = DFG_JSConstant, .opInfo = P(&v) };
    DFGNode str = { .op = DFG_StringFromCharCode, .children.child = { as(&ch, Int32Use) } };
    CHECK(DFG_doesGC(&g, &str));
    str.op = DFG_StringFromCodePoint;
    CHECK(DFG_doesGC(&g, &str));
}

static void localEffects(void *a, void *b)
{
    (void)b;
    bool full = a != NULL;
    World w = { 0 };
    Arena_begin(&w.arena);
    DFGGraph_init(&w.g, &w.arena);
    w.g.planStage = DFG_AfterFixup;
    w.g.form = DFG_ThreadedCPS;
    w.b[0] = DFGBasicBlock_new(&w.g, 0, 1);
    Vector_append(&w.arena, &w.g.blocks, w.b[0]);
    DFGVariableAccessData vars[98] = { 0 };
    w.g.operands.locals = 98;
    DFGNode base = { 0 }, index = { 0 }, value = { 0 };
    DFGArrayMode mode = { .type = full ? Array_Double : Array_Contiguous, .arrayClass = Array_IsArray, .speculation = Array_InBounds };
    if (full) {
        for (int i = 0; i < 98; i++) {
            vars[i].operand = (DFGOperand){ DFG_OPERAND_LOCAL, i };
            put(&w, 0, DFG_GetLocal, P(&vars[i]), DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        }
    } else {
        DFGNode *load = putMany(&w, 0, DFG_GetByVal, 0, 3, (DFGEdge[]){ as(&base, KnownCellUse), as(&index, Int32Use), as(&base, KnownCellUse) });
        DFGNode_setArrayMode(load, mode);
    }
    DFGNode *store = putMany(&w, 0, DFG_PutByVal, 0, 4, (DFGEdge[]){ as(&base, KnownCellUse), as(&index, Int32Use), as(&value, full ? DoubleRepUse : UntypedUse), as(&base, KnownCellUse) });
    mode.action = Array_Write;
    DFGNode_setArrayMode(store, mode);
    if (full)
        put(&w, 0, DFG_GetLocal, P(&vars[0]), DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    CHECK(DFG_performLocalCSE(&w.g));
    if (full)
        CHECK(w.g.form == DFG_LoadStore);
    else
        CHECK(store->op == DFG_PutByValDirectResolved);
    Arena_end(&w.arena);
}

static void addAll(void)
{
    static const CSECase cases[] = { { DFG_LoadStore, 40, 1500, 10 }, { DFG_LoadStore, 140, 300, 15 }, { DFG_LoadStore, 400, 150, 10 }, { DFG_SSA, 12, 3000, 6 }, { DFG_SSA, 60, 700, 12 } };
    Options.maxDFGNodesInBasicBlockForPreciseAnalysis = 160;
    Test_add("frameBounds", frameBounds, NULL, NULL);
    Test_add("symbolComparison", symbolComparison, NULL, NULL);
    Test_add("gcEffects", gcEffects, NULL, NULL);
    Test_add("resolveStore", localEffects, NULL, NULL);
    Test_add("fullMap", localEffects, (void *)1, NULL);
    Test_add("pureVarargs", pureVarargs, NULL, NULL);
    Test_add("heapsOverlap", heapsOverlap, NULL, NULL);
    Test_add("localSmall", sameProgram, (void *)&cases[0], NULL);
    Test_add("localLarge", sameProgram, (void *)&cases[1], NULL);
    Test_add("localHuge", sameProgram, (void *)&cases[2], NULL);
    Test_add("globalSmall", sameProgram, (void *)&cases[3], NULL);
    Test_add("globalLarge", sameProgram, (void *)&cases[4], NULL);
}
int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
