/// JavaScriptCore: b3/air/AirFixObviousSpills.cpp (BSD, two clauses). Written anew in C.
///
/// What the allocator has left behind. Forwards through the blocks goes a set of facts: this register holds this constant, this spill slot holds this constant, this register holds what this slot holds. A
/// move that makes true what is known goes; an operand on the stack becomes the register or the constant; a large constant that is near one in a register becomes an addition.
#include "AirInternal.h"
#include "options.h"

enum { registerCount = 64 };
/// ZExt32: the register holds the lower half of the slot, its own upper half is zero. Match32: only the lower halves are the same.
typedef enum RegSlotMode { RegSlot_AllBits, RegSlot_ZExt32, RegSlot_Match32 } RegSlotMode;
typedef struct RegSlot { AirStackSlot *slot; Reg reg; uint8_t mode; } RegSlot;
typedef struct SlotConst { AirStackSlot *slot; int64_t constant; } SlotConst;
typedef struct State {
    uint64_t constRegs, regSlotRegs;
    int64_t constants[registerCount];
    Vector(SlotConst) slotConst;
    Vector(RegSlot) regSlot;
} State;

typedef struct FixObviousSpills {
    AirCode *code;
    Arena *arena;
    State *atHead, state;
    AirBasicBlock *block;
    uint32_t instIndex;
    Vector(AirArg) savedArgs;
    bool didThings;
} FixObviousSpills;

static bool State_isEmpty(const State *s) { return !s->constRegs && !s->slotConst.size && !s->regSlot.size; }
static void State_copy(Arena *arena, State *to, const State *from)
{
    to->constRegs = from->constRegs, to->regSlotRegs = from->regSlotRegs;
    for (uint64_t left = from->constRegs; left; left &= left - 1)
        to->constants[__builtin_ctzll(left)] = from->constants[__builtin_ctzll(left)];
    Vector_resize(arena, &to->slotConst, from->slotConst.size);
    Vector_resize(arena, &to->regSlot, from->regSlot.size);
    if (from->slotConst.size)
        memcpy(to->slotConst.data, from->slotConst.data, from->slotConst.size * sizeof *from->slotConst.data);
    if (from->regSlot.size)
        memcpy(to->regSlot.data, from->regSlot.data, from->regSlot.size * sizeof *from->regSlot.data);
}

/// The first fact about a slot, NULL if there is none.
static const RegSlot *State_regSlot(const State *s, const AirStackSlot *slot)
{
    Vector_for(&s->regSlot, i) {
        if (s->regSlot.data[i].slot == slot)
            return &s->regSlot.data[i];
    }
    return NULL;
}
static const SlotConst *State_slotConst(const State *s, const AirStackSlot *slot)
{
    Vector_for(&s->slotConst, i) {
        if (s->slotConst.data[i].slot == slot)
            return &s->slotConst.data[i];
    }
    return NULL;
}

static void State_rebuildRegSlotRegs(State *s)
{
    s->regSlotRegs = 0;
    Vector_for(&s->regSlot, i)
        s->regSlotRegs |= RegisterSet_bit(s->regSlot.data[i].reg);
}
static void State_clobberReg(State *s, Reg reg)
{
    s->constRegs &= ~RegisterSet_bit(reg);
    if (!(s->regSlotRegs & RegisterSet_bit(reg)))
        return;
    uint32_t kept = 0;
    Vector_for(&s->regSlot, i) {
        if (s->regSlot.data[i].reg != reg)
            s->regSlot.data[kept++] = s->regSlot.data[i];
    }
    s->regSlot.size = kept;
    s->regSlotRegs &= ~RegisterSet_bit(reg);
}
static void State_clobberSlot(State *s, const AirStackSlot *slot)
{
    uint32_t kept = 0;
    Vector_for(&s->slotConst, i) {
        if (s->slotConst.data[i].slot != slot)
            s->slotConst.data[kept++] = s->slotConst.data[i];
    }
    s->slotConst.size = kept;
    kept = 0;
    Vector_for(&s->regSlot, i) {
        if (s->regSlot.data[i].slot != slot)
            s->regSlot.data[kept++] = s->regSlot.data[i];
    }
    if (kept == s->regSlot.size)
        return;
    s->regSlot.size = kept;
    State_rebuildRegSlotRegs(s);
}

static bool SlotConst_isLess(const SlotConst *a, const SlotConst *b) { return a->slot->index < b->slot->index || (a->slot == b->slot && a->constant < b->constant); }
/// The mode does not count: State_merge() cares for it.
static bool RegSlot_isLess(const RegSlot *a, const RegSlot *b) { return a->slot->index < b->slot->index || (a->slot == b->slot && a->reg < b->reg); }
static void State_sort(State *s)
{
    for (uint32_t i = 1; i < s->slotConst.size; i++) {
        SlotConst fact = s->slotConst.data[i];
        uint32_t at = i;
        for (; at && SlotConst_isLess(&fact, &s->slotConst.data[at - 1]); at--)
            s->slotConst.data[at] = s->slotConst.data[at - 1];
        s->slotConst.data[at] = fact;
    }
    for (uint32_t i = 1; i < s->regSlot.size; i++) {
        RegSlot fact = s->regSlot.data[i];
        uint32_t at = i;
        for (; at && RegSlot_isLess(&fact, &s->regSlot.data[at - 1]); at--)
            s->regSlot.data[at] = s->regSlot.data[at - 1];
        s->regSlot.data[at] = fact;
    }
}

/// Keeps what both know. Both are sorted. Two that know a register and a slot in different ways agree on the lower halves.
static bool State_merge(State *s, const State *other)
{
    bool changed = false;
    uint64_t surviving = 0;
    for (uint64_t left = s->constRegs & other->constRegs; left; left &= left - 1) {
        int reg = __builtin_ctzll(left);
        if (s->constants[reg] == other->constants[reg])
            surviving |= RegisterSet_bit(reg);
    }
    changed |= surviving != s->constRegs;
    s->constRegs = surviving;

    uint32_t kept = 0, at = 0;
    Vector_for(&s->slotConst, i) {
        SlotConst fact = s->slotConst.data[i];
        while (at < other->slotConst.size && SlotConst_isLess(&other->slotConst.data[at], &fact))
            at++;
        if (at < other->slotConst.size && other->slotConst.data[at].slot == fact.slot && other->slotConst.data[at].constant == fact.constant)
            s->slotConst.data[kept++] = fact;
    }
    changed |= kept != s->slotConst.size;
    s->slotConst.size = kept;

    kept = at = 0;
    Vector_for(&s->regSlot, i) {
        RegSlot fact = s->regSlot.data[i];
        while (at < other->regSlot.size && RegSlot_isLess(&other->regSlot.data[at], &fact))
            at++;
        if (at == other->regSlot.size || other->regSlot.data[at].slot != fact.slot || other->regSlot.data[at].reg != fact.reg)
            continue;
        if (fact.mode != RegSlot_Match32 && fact.mode != other->regSlot.data[at].mode) {
            fact.mode = RegSlot_Match32;
            changed = true;
        }
        s->regSlot.data[kept++] = fact;
    }
    changed |= kept != s->regSlot.size;
    s->regSlot.size = kept;
    if (changed)
        State_rebuildRegSlotRegs(s);
    return changed;
}

static bool isSpillSlot(const AirArg *a) { return a->kind == AirArg_Stack && AirStackSlot_isSpill(a->slot); }

/// What is true behind an instruction, at most one fact of each kind.
typedef struct Aliases { bool hasRegConst, hasSlotConst, hasRegSlot; Reg reg; int64_t constant; SlotConst slotConst; RegSlot regSlot; } Aliases;
static bool constantFor(const State *s, const AirArg *a, int64_t *constant)
{
    if (a->kind == AirArg_Tmp) {
        Reg reg = AirTmp_reg(a->base);
        *constant = s->constants[reg];
        return s->constRegs & RegisterSet_bit(reg);
    }
    const SlotConst *known = State_slotConst(s, a->slot);
    if (known)
        *constant = known->constant;
    return known;
}
static void noteRegConst(Aliases *a, const AirArg *reg, int64_t constant) { a->hasRegConst = true, a->reg = AirTmp_reg(reg->base), a->constant = constant; }
static void noteSlotConst(Aliases *a, const AirArg *slot, int64_t constant) { a->hasSlotConst = true, a->slotConst = (SlotConst){ slot->slot, constant }; }
static void noteRegSlot(Aliases *a, const AirArg *reg, const AirArg *slot, RegSlotMode mode) { a->hasRegSlot = true, a->regSlot = (RegSlot){ slot->slot, AirTmp_reg(reg->base), (uint8_t)mode }; }

static Aliases aliasesOf(const State *s, AirInst *inst)
{
    Aliases result = { 0 };
    bool isMove = inst->opcode == Air_Move, isMove32 = inst->opcode == Air_Move32, isMoveFloat = inst->opcode == Air_MoveFloat;
    if (!isMove && !isMove32 && !isMoveFloat && inst->opcode != Air_MoveDouble)
        return result;
    const AirArg *from = &AirInst_args(inst)[0], *to = &AirInst_args(inst)[1];
    int64_t constant;
    if ((isMove || isMove32) && AirArg_isSomeImm(from)) {
        constant = isMove ? from->value : (int64_t)(uint32_t)from->value;
        if (AirArg_isReg(to))
            noteRegConst(&result, to, constant);
        else if (isSpillSlot(to))
            noteSlotConst(&result, to, constant);
    } else if (isSpillSlot(from) && AirArg_isReg(to)) {
        if ((isMove || isMove32) && constantFor(s, from, &constant))
            noteRegConst(&result, to, isMove ? constant : (int64_t)(uint32_t)constant);
        noteRegSlot(&result, to, from, isMove32 ? RegSlot_ZExt32 : isMoveFloat ? RegSlot_Match32 : RegSlot_AllBits);
    } else if (AirArg_isReg(from) && isSpillSlot(to)) {
        if ((isMove || isMove32) && constantFor(s, from, &constant))
            noteSlotConst(&result, to, isMove ? constant : (int64_t)(uint32_t)constant);
        noteRegSlot(&result, from, to, isMove32 || isMoveFloat ? RegSlot_Match32 : RegSlot_AllBits);
    }
    return result;
}
static void addInstAliases(FixObviousSpills *f)
{
    State *s = &f->state;
    Aliases a = aliasesOf(s, &f->block->insts.data[f->instIndex]);
    if (a.hasRegConst) {
        s->constRegs |= RegisterSet_bit(a.reg);
        s->constants[a.reg] = a.constant;
    }
    if (a.hasSlotConst)
        Vector_append(f->arena, &s->slotConst, a.slotConst);
    if (a.hasRegSlot) {
        Vector_append(f->arena, &s->regSlot, a.regSlot);
        s->regSlotRegs |= RegisterSet_bit(a.regSlot.reg);
    }
}
/// Whether one of the facts that the instruction would make is known already.
static bool isKnown(const State *s, const Aliases *a)
{
    if (a->hasRegConst && s->constRegs & RegisterSet_bit(a->reg) && s->constants[a->reg] == a->constant)
        return true;
    if (a->hasSlotConst) {
        Vector_for(&s->slotConst, i) {
            if (s->slotConst.data[i].slot == a->slotConst.slot && s->slotConst.data[i].constant == a->slotConst.constant)
                return true;
        }
    }
    if (a->hasRegSlot && s->regSlotRegs & RegisterSet_bit(a->regSlot.reg)) {
        Vector_for(&s->regSlot, i) {
            if (s->regSlot.data[i].slot == a->regSlot.slot && s->regSlot.data[i].reg == a->regSlot.reg && s->regSlot.data[i].mode == a->regSlot.mode)
                return true;
        }
    }
    return false;
}

typedef struct Clobbering { State *state; bool (*isWhichDef)(AirArgRole role); } Clobbering;
static void clobberTmp(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    const Clobbering *c = data;
    if (c->isWhichDef(role) && AirTmp_isReg(*tmp))
        State_clobberReg(c->state, AirTmp_reg(*tmp));
}
static void clobberArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    const Clobbering *c = data;
    if (c->isWhichDef(role) && isSpillSlot(arg))
        State_clobberSlot(c->state, arg->slot);
    if ((c->isWhichDef(role) || arg->kind == AirArg_PreIndex || arg->kind == AirArg_PostIndex) && (c->state->constRegs || c->state->regSlot.size))
        AirArg_forEachTmp(arg, role, bank, width, clobberTmp, data);
}
static void clobberDefs(FixObviousSpills *f, bool (*isWhichDef)(AirArgRole role), bool early, bool late)
{
    AirInst *inst = &f->block->insts.data[f->instIndex];
    AirInst_forEachArg(inst, clobberArg, &(Clobbering){ &f->state, isWhichDef });
    if (inst->opcode != Air_Patch)
        return;
    uint64_t regs = (early ? AirInst_extraEarlyClobberedRegs(inst).bits : 0) | (late ? AirInst_extraClobberedRegs(inst).bits : 0);
    for (; regs; regs &= regs - 1)
        State_clobberReg(&f->state, (Reg)__builtin_ctzll(regs));
}

/// Only what an instruction reads early and does not write can change its place: a late use could meet a late clobber, which nobody looks at here.
static void replaceArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank;
    FixObviousSpills *f = data;
    if (!isSpillSlot(arg) || !AirArg_isEarlyUse(role) || AirArg_isAnyDef(role))
        return;
    const RegSlot *inReg = State_regSlot(&f->state, arg->slot);
    if (inReg) {
        if (width != Width32 && (width != Width64 || inReg->mode != RegSlot_AllBits))
            return;
        *arg = AirArg_tmp(AirTmp_fromReg(inReg->reg));
        f->didThings = true;
        return;
    }
    const SlotConst *known = State_slotConst(&f->state, arg->slot);
    if (known) {
        *arg = AirArg_isValidImmForm(known->constant) ? AirArg_imm(known->constant) : AirArg_bigImm(known->constant);
        f->didThings = true;
    }
}
static void replaceArgIfValid(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    FixObviousSpills *f = data;
    AirArg before = *arg;
    replaceArg(data, arg, role, bank, width);
    if (!AirInst_isValidForm(&f->block->insts.data[f->instIndex]))
        *arg = before;
}

/// A large constant out of one in a register: an addition with three operands is the only cheap way that all processors have.
static void deriveBigImm(FixObviousSpills *f, AirInst *inst)
{
    AirArg to = AirInst_args(inst)[1];
    uint64_t wanted = (uint64_t)AirInst_args(inst)[0].value;
    for (uint64_t regs = f->state.constRegs; regs; regs &= regs - 1) {
        Reg reg = (Reg)__builtin_ctzll(regs);
        uint64_t delta = wanted - (uint64_t)f->state.constants[reg];
        if (!AirArg_isValidImmForm((int64_t)delta))
            continue;
        AirArg from = AirArg_tmp(AirTmp_fromReg(reg));
        *inst = delta ? AirInst_of(f->code, Air_Add64, inst->origin, AirArg_imm((int64_t)delta), from, to) : AirInst_of(f->code, Air_Move, inst->origin, from, to);
        return;
    }
}

/// A write of 32 bits also clears the upper half of a slot of 8 bytes, and that a register and the slot agree on the lower halves does not say that this half is zero already.
static bool clearsUpperHalf(AirInst *inst)
{
    const AirArg *args = AirInst_args(inst);
    return (inst->opcode == Air_Move32 || inst->opcode == Air_MoveFloat) && isSpillSlot(&args[1]) && args[1].slot->byteSize > 4;
}

static void fixInst(FixObviousSpills *f)
{
    AirInst *inst = &f->block->insts.data[f->instIndex];
    Aliases aliases = aliasesOf(&f->state, inst);
    aliases.hasRegSlot &= !clearsUpperHalf(inst);
    if (isKnown(&f->state, &aliases)) {
        *inst = (AirInst){ 0 };
        return;
    }
    AirArg *args = AirInst_args(inst);
    if (inst->opcode == Air_Move && args[0].kind == AirArg_BigImm && AirArg_isReg(&args[1]) && Air_isValidFormOf(Air_Add64, AirArg_Imm, AirArg_Tmp, AirArg_Tmp)) {
        deriveBigImm(f, inst);
        return;
    }
    if (!f->state.slotConst.size && !f->state.regSlot.size)
        return;
    bool mentionsSpillSlot = false;
    for (uint32_t i = 0; i < inst->numArgs; i++)
        mentionsSpillSlot |= isSpillSlot(&args[i]);
    if (!mentionsSpillSlot)
        return;
    f->savedArgs.size = 0;
    for (uint32_t i = 0; i < inst->numArgs; i++)
        Vector_append(f->arena, &f->savedArgs, args[i]);
    f->didThings = false;
    AirInst_forEachArg(inst, replaceArg, f);
    if (!f->didThings || AirInst_isValidForm(inst))
        return;
    memcpy(args, f->savedArgs.data, inst->numArgs * sizeof *args);
    AirInst_forEachArg(inst, replaceArgIfValid, f);
}

static void executeBlock(FixObviousSpills *f, AirBasicBlock *block)
{
    f->block = block;
    State_copy(f->arena, &f->state, &f->atHead[block->index]);
    for (f->instIndex = 0; f->instIndex < block->insts.size; f->instIndex++) {
        if (!State_isEmpty(&f->state))
            clobberDefs(f, AirArg_isAnyDef, true, true);
        addInstAliases(f);
    }
    State_sort(&f->state);
}

/// In the reverse of the post order: a block is done again if the facts at its head have become fewer.
static void computeAliases(FixObviousSpills *f)
{
    AirCode *c = f->code;
    CFG cfg = AirCode_cfg(c);
    NodeList order = { 0 };
    CFG_blocksInPostOrder(f->arena, &cfg, &order);
    uint32_t count = order.size, *position = Arena_allocate(f->arena, c->blocks.size * sizeof *position);
    for (uint32_t i = 0; i < count; i++)
        position[order.data[count - 1 - i]] = i;
    BitVector shouldVisit = { 0 }, notBottom = { 0 };
    BitVector_ensure(f->arena, &shouldVisit, c->blocks.size);
    BitVector_ensure(f->arena, &notBottom, c->blocks.size);
    BitVector_set(f->arena, &shouldVisit, 0);
    BitVector_set(f->arena, &notBottom, order.data[count - 1]);
    for (uint32_t cursor = 0; (cursor = BitVector_find(&shouldVisit, cursor, true)) < count;) {
        BitVector_clear(&shouldVisit, cursor);
        AirBasicBlock *block = c->blocks.data[order.data[count - 1 - cursor]];
        executeBlock(f, block);
        uint32_t next = cursor + 1;
        Vector_for(&block->successors, i) {
            uint32_t successor = block->successors.data[i].block->index;
            if (BitVector_get(&notBottom, successor)) {
                if (!State_merge(&f->atHead[successor], &f->state))
                    continue;
            } else {
                State_copy(f->arena, &f->atHead[successor], &f->state);
                BitVector_set(f->arena, &notBottom, successor);
            }
            BitVector_set(f->arena, &shouldVisit, position[successor]);
            if (position[successor] < next)
                next = position[successor];
        }
        cursor = next;
    }
}

static void fixCode(FixObviousSpills *f)
{
    AirCode_forEachBlock(f->code, block) {
        f->block = block;
        State_copy(f->arena, &f->state, &f->atHead[block->index]);
        for (f->instIndex = 0; f->instIndex < block->insts.size; f->instIndex++) {
            if (!State_isEmpty(&f->state)) {
                clobberDefs(f, AirArg_isEarlyDef, true, false);
                fixInst(f);
                clobberDefs(f, AirArg_isLateDef, false, true);
            }
            addInstAliases(f);
        }
    }
}

void Air_fixObviousSpills(AirCode *c)
{
    AirPhaseScope_begin(c, "fixObviousSpills");
    Arena arena;
    Arena_begin(&arena);
    FixObviousSpills f = { .code = c, .arena = &arena };
    f.atHead = Arena_allocate(&arena, c->blocks.size * sizeof *f.atHead);
    computeAliases(&f);
    fixCode(&f);
    Arena_end(&arena);
    AirPhaseScope_end(c);
}
