/// JavaScriptCore: b3/air/AirRegLiveness.h, AirRegLiveness.cpp, AirLogRegisterPressure.cpp (BSD, two clauses). Written anew in C. There are few registers, so a set is two words and no Liveness
/// of wtf_graph.h is needed.
#include "AirInternal.h"

static void addReg(RegisterSet *set, Reg reg, Width width)
{
    set->bits |= RegisterSet_bit(reg);
    if (width > Width64)
        set->upper |= RegisterSet_bit(reg);
}
static void merge(RegisterSet *into, RegisterSet from) { into->bits |= from.bits, into->upper |= from.upper; }
/// Takes the whole register out, whatever width was written.
static void removeRegs(RegisterSet *from, RegisterSet what) { from->bits &= ~what.bits, from->upper &= ~what.bits; }
static bool subsumes(RegisterSet a, RegisterSet b) { return !(b.bits & ~a.bits) && !(b.upper & ~a.upper); }

static void collectReg(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank;
    AirRegActions *at = data;
    if (!AirTmp_isReg(*tmp))
        return;
    Reg reg = AirTmp_reg(*tmp);
    if (AirArg_isEarlyUse(role))
        addReg(&at[0].use, reg, width);
    if (AirArg_isEarlyDef(role))
        addReg(&at[0].def, reg, width);
    if (AirArg_isLateUse(role))
        addReg(&at[1].use, reg, width);
    if (AirArg_isLateDef(role))
        addReg(&at[1].def, reg, width);
}

void AirRegLiveness_compute(Arena *arena, AirCode *c, AirRegLiveness *l)
{
    uint32_t size = c->blocks.size;
    l->atHead = Arena_allocate(arena, (size + 1) * sizeof *l->atHead);
    l->atTail = Arena_allocate(arena, (size + 1) * sizeof *l->atTail);
    l->actions = Arena_allocate(arena, (size + 1) * sizeof *l->actions);
    Arena scratch;
    Arena_begin(&scratch);
    RegisterSet *gen = Arena_allocate(&scratch, (size + 1) * sizeof *gen), *kill = Arena_allocate(&scratch, (size + 1) * sizeof *kill);

    AirCode_forEachBlock(c, block) {
        uint32_t numInsts = block->insts.size;
        AirRegActions *actions = l->actions[block->index] = Arena_allocate(arena, (numInsts + 1) * sizeof *actions);
        Vector_for(&block->insts, i)
            AirInst_forEachTmp(&block->insts.data[i], collectReg, &actions[i]);
        RegisterSet workset = { 0, 0 };
        for (uint32_t i = numInsts; i--;) {
            removeRegs(&workset, actions[i + 1].def);
            merge(&workset, actions[i].use);
        }
        removeRegs(&workset, actions[0].def);
        gen[block->index] = workset;
        for (uint32_t i = 0; i <= numInsts; i++)
            merge(&kill[block->index], actions[i].def);
        merge(&l->atTail[block->index], actions[numInsts].use);
    }

    CFG cfg = AirCode_cfg(c);
    NodeList postOrder = { 0 }, worklist = { 0 };
    CFG_blocksInPostOrder(&scratch, &cfg, &postOrder);
    BitVector dirtyBlocks = { 0 };
    BitVector_ensure(&scratch, &dirtyBlocks, size);
    for (uint32_t i = postOrder.size; i--;) {
        BitVector_set(&scratch, &dirtyBlocks, postOrder.data[i]);
        Vector_append(&scratch, &worklist, postOrder.data[i]);
    }
    AirCode_forEachBlock(c, block) {
        if (!BitVector_get(&dirtyBlocks, block->index)) {
            BitVector_set(&scratch, &dirtyBlocks, block->index);
            Vector_append(&scratch, &worklist, block->index);
        }
    }

    while (worklist.size) {
        uint32_t index = Vector_takeLast(&worklist);
        BitVector_clear(&dirtyBlocks, index);
        RegisterSet liveAtHead = l->atTail[index];
        removeRegs(&liveAtHead, kill[index]);
        merge(&liveAtHead, gen[index]);
        if (subsumes(l->atHead[index], liveAtHead))
            continue;
        l->atHead[index] = liveAtHead;
        const AirBasicBlock *block = c->blocks.data[index];
        Vector_for(&block->predecessors, i) {
            uint32_t predecessor = block->predecessors.data[i]->index;
            if (subsumes(l->atTail[predecessor], liveAtHead))
                continue;
            merge(&l->atTail[predecessor], liveAtHead);
            if (!BitVector_get(&dirtyBlocks, predecessor)) {
                BitVector_set(&scratch, &dirtyBlocks, predecessor);
                Vector_append(&scratch, &worklist, predecessor);
            }
        }
    }
    Arena_end(&scratch);
}

#ifdef LOKMA_JIT_TESTS
static void addClobberedReg(void *data, AirTmp tmp, AirArgRole role, Bank bank, Width width, bool preserves64)
{
    (void)role, (void)bank, (void)preserves64;
    if (AirTmp_isReg(tmp))
        addReg(data, AirTmp_reg(tmp), width);
}

typedef struct PressureLine { void (*print)(void *, const char *); void *data; uint32_t length; } PressureLine;
static void putPart(void *data, const char *text)
{
    PressureLine *line = data;
    line->length += (uint32_t)strlen(text);
    line->print(line->data, text);
}

void Air_logRegisterPressure(AirCode *c, void (*print)(void *, const char *), void *data)
{
    enum { totalColumns = 200, registerColumns = 100, longestName = 8 };
    Arena scratch;
    Arena_begin(&scratch);
    AirRegLiveness liveness;
    AirRegLiveness_compute(&scratch, c, &liveness);
    AirCode_forEachBlock(c, block) {
        RegisterSet *sets = Arena_allocate(&scratch, (block->insts.size + 1) * sizeof *sets);
        AirRegLocalCalc calc = AirRegLocalCalc_begin(&liveness, block);
        for (uint32_t i = block->insts.size; i--;) {
            AirRegLocalCalc_execute(&calc, i);
            sets[i] = calc.live;
            AirInst_forEachTmpDefWithExtraClobberedRegs(i ? &block->insts.data[i - 1] : NULL, &block->insts.data[i], addClobberedReg, &sets[i]);
        }
        AirPrinter out = { print, data };
        AirPrinter_format(&out, "BB#%u: ; frequency = %f\n", block->index, block->frequency);
        Vector_for(&block->insts, i) {
            PressureLine line = { print, data, 0 };
            putPart(&line, "   ");
            for (uint64_t left = sets[i].bits; left; left &= left - 1) {
                if (line.length + longestName > totalColumns) {
                    print(data, "\n");
                    line.length = 0;
                    putPart(&line, "       ");
                }
                putPart(&line, " ");
                AirTmp_dump(AirTmp_fromReg((Reg)__builtin_ctzll(left)), putPart, &line);
            }
            if (sets[i].bits)
                putPart(&line, ":");
            if (line.length > registerColumns) {
                print(data, "\n");
                line.length = 0;
            }
            AirPrinter_format(&out, "%*s ", (int)(registerColumns - line.length), "");
            AirInst_dump(&block->insts.data[i], print, data);
            print(data, "\n");
        }
    }
    Arena_end(&scratch);
}
#endif
