/// JavaScriptCore: b3/air/AirEmitShuffle.cpp (BSD, two clauses). Written anew in C. Several moves at once become a row of single ones.
///
/// A shift is a tree of moves, written from its leaves: (a => b, b => c) is "Move b, c; Move a, b". A rotate is a ring, by swaps or with one place put aside; the trees that hang on it are its
/// fringe and go first. Everything is written backwards, pack by pack, because a register that is written last is a free scratch for all that stands in front of it.
///
/// JavaScriptCore keeps sources in a HashMap and so takes them in the order of their hashes; here they go in the order of the pairs.
#include "AirEmitShuffle.h"

static AirArg tmpArg(AirTmp tmp) { return AirArg_tmp(tmp); }

AirOpcode Air_moveFor(Bank bank, Width width)
{
    switch (width) {
    case Width32:
        return bank == GP ? Air_Move32 : Air_MoveFloat;
    case Width64:
        return bank == GP ? Air_Move : Air_MoveDouble;
    case Width128:
        Air_check(bank == FP, "128 bits in a general register");
        return Air_MoveVector;
    case Width8: case Width16:
        break;
    }
    Air_unreachable("a shuffle of less than 32 bits");
}

Bank AirShufflePair_bank(const AirShufflePair *pair)
{
    if (AirArg_isMemory(&pair->from) && AirArg_isMemory(&pair->to) && pair->width > Width64)
        return FP;
    return AirArg_isGP(&pair->from) && AirArg_isGP(&pair->to) ? GP : FP;
}

uint32_t AirShufflePair_insts(AirCode *c, const AirShufflePair *pair, B3Value *origin, AirInst into[2])
{
    Bank bank = AirShufflePair_bank(pair);
    AirOpcode move = Air_moveFor(bank, pair->width);
    if (AirArg_isMemory(&pair->from) && AirArg_isMemory(&pair->to)) {
        into[0] = AirInst_of(c, move, origin, pair->from, pair->to, tmpArg(AirCode_newTmp(c, bank)));
        return 1;
    }
    if (Air_isValidFormOf(move, pair->from.kind, pair->to.kind)) {
        into[0] = AirInst_of(c, move, origin, pair->from, pair->to);
        return 1;
    }
    Air_check(AirArg_isSomeImm(&pair->from), "a move without a form");
    AirArg tmp = tmpArg(AirCode_newTmp(c, bank));
    into[0] = AirInst_of(c, Air_Move, origin, AirArg_bigImm(pair->from.value), tmp);
    into[1] = AirInst_of(c, move, origin, tmp, pair->to);
    return 2;
}

AirInst Air_createShuffle(AirCode *c, B3Value *origin, const AirShufflePair *pairs, uint32_t count)
{
    Air_check(count <= UINT16_MAX / 3, "too many moves at once");
    Arena scratch;
    Arena_begin(&scratch);
    AirArg *args = Arena_allocate(&scratch, (count * 3 + 1) * sizeof *args);
    for (uint32_t i = 0; i < count; i++) {
        args[i * 3] = pairs[i].from;
        args[i * 3 + 1] = pairs[i].to;
        args[i * 3 + 2] = AirArg_widthArg(pairs[i].width);
    }
    AirInst result = AirInst_make(c, Air_Shuffle, origin, count * 3, args);
    Arena_end(&scratch);
    return result;
}

typedef Vector(uint32_t) PairList;
typedef struct Rotate { PairList loop, fringe; } Rotate;
/// A place that is a source or a target. `first`: its pairs as a source, linked by `nextPair`. `isMapped`: they wait to be taken. `shift`: the shift that begins here.
typedef struct Place { AirArg arg; uint32_t first, last, nextInBucket, visit, shift; bool isMapped; } Place;
enum { nothing = UINT32_MAX };

typedef struct Shuffler {
    AirCode *code;
    Arena *arena;
    B3Value *origin;
    Bank bank;
    AirArg scratches[2];
    AirOpcode conservativeMove;
    Vector(AirInst) result;
    /// Where each finished pack ends.
    Vector(uint32_t) packs;
    Vector(AirShufflePair) pairs;
    Vector(Place) places;
    HashMap buckets;
} Shuffler;

static uint64_t hashOf(const AirArg *a)
{
    uint64_t words[4], hash = 0;
    memcpy(words, a, sizeof words);
    for (int i = 0; i < 4; i++) {
        hash = (hash ^ words[i]) * UINT64_C(0x9e3779b97f4a7c15);
        hash ^= hash >> 32;
    }
    return hash;
}

static uint32_t placeOf(Shuffler *s, const AirArg *arg)
{
    bool isNew;
    uint64_t *bucket = HashMap_add(s->arena, &s->buckets, hashOf(arg), s->places.size, &isNew);
    uint32_t next = nothing;
    if (!isNew) {
        next = (uint32_t)*bucket;
        for (uint32_t i = next; i != nothing; i = s->places.data[i].nextInBucket) {
            if (AirArg_equals(&s->places.data[i].arg, arg))
                return i;
        }
        *bucket = s->places.size;
    }
    Vector_append(s->arena, &s->places, (Place){ .arg = *arg, .first = nothing, .last = nothing, .nextInBucket = next, .shift = nothing });
    return s->places.size - 1;
}

static void append(Shuffler *s, AirOpcode opcode, AirArg from, AirArg to) { Vector_append(s->arena, &s->result, AirInst_of(s->code, opcode, s->origin, from, to)); }
static void commitResult(Shuffler *s) { Vector_append(s->arena, &s->packs, s->result.size); }

static AirTmp findPossibleScratch(const Shuffler *s, const AirArg *a, const AirArg *b)
{
    __auto_type regs = &s->code->regsInPriorityOrder[s->bank];
    Vector_for(regs, i) {
        AirTmp tmp = AirTmp_fromReg(regs->data[i]);
        if (!AirArg_usesTmp(a, tmp) && !AirArg_usesTmp(b, tmp))
            return tmp;
    }
    return 0;
}

/// A scratch that was given, or `possibleScratch` whose value waits in the memory that was given. 0 if there is neither.
static AirTmp getScratch(Shuffler *s, int index, AirTmp possibleScratch)
{
    if (AirArg_isTmp(&s->scratches[index]))
        return s->scratches[index].base;
    if (possibleScratch)
        append(s, s->conservativeMove, tmpArg(possibleScratch), s->scratches[index]);
    return possibleScratch;
}

static void returnScratch(Shuffler *s, int index, AirTmp tmp)
{
    AirArg arg = tmpArg(tmp);
    if (!AirArg_equals(&arg, &s->scratches[index]))
        append(s, s->conservativeMove, s->scratches[index], arg);
}

static void handleShiftPair(Shuffler *s, const AirShufflePair *pair, int scratchIndex)
{
    AirOpcode move = Air_moveFor(s->bank, pair->width);
    if (Air_isValidFormOf(move, pair->from.kind, pair->to.kind)) {
        append(s, move, pair->from, pair->to);
        return;
    }
    AirTmp scratch = getScratch(s, scratchIndex, findPossibleScratch(s, &pair->from, &pair->to));
    Air_check(scratch, "a shuffle that leaves no register");
    if (Air_isValidFormOf(move, pair->from.kind, AirArg_Tmp))
        append(s, move, pair->from, tmpArg(scratch));
    else {
        Air_check(AirArg_isSomeImm(&pair->from) && s->bank == GP, "a move without a form");
        append(s, Air_Move, AirArg_bigImm(pair->from.value), tmpArg(scratch));
    }
    append(s, move, tmpArg(scratch), pair->to);
    returnScratch(s, scratchIndex, scratch);
}

static void handleShift(Shuffler *s, const PairList *shift)
{
    for (uint32_t i = shift->size; i--;)
        handleShiftPair(s, &s->pairs.data[shift->data[i]], 0);
}

static const AirArg *lastTarget(const Shuffler *s, const PairList *shift) { return &s->pairs.data[Vector_last(shift)].to; }

/// UpdateScratch: what stands in front of this shift may use the register that it writes last.
static void handleShiftAndUpdateScratch(Shuffler *s, const PairList *shift)
{
    handleShift(s, shift);
    const AirArg *last = lastTarget(s, shift);
    if (!AirArg_isTmp(last))
        return;
    for (int i = 0; i < 2; i++) {
        Air_check(!AirArg_equals(&s->scratches[i], last), "a scratch that is a target");
        if (!AirArg_isTmp(&s->scratches[i])) {
            s->scratches[i] = *last;
            break;
        }
    }
}

typedef struct SwapKind { bool canSwap; AirOpcode swap; Width width; } SwapKind;
/// No processor here has a swap for fractions, and arm64 has none at all.
static SwapKind swapFor(const Shuffler *s, const PairList *loop)
{
    SwapKind kind = { false, Air_Swap32, Width32 };
    if (s->bank != GP)
        return kind;
    bool hasMemory = false, hasIndex = false;
    Vector_for(loop, i) {
        const AirShufflePair *pair = &s->pairs.data[loop->data[i]];
        if (pair->width == Width64) {
            kind.swap = Air_Swap64;
            kind.width = Width64;
        } else
            Air_check(pair->width == Width32, "a rotate of an unknown width");
        hasMemory |= AirArg_isMemory(&pair->from) || AirArg_isMemory(&pair->to);
        hasIndex |= pair->from.kind == AirArg_Index || pair->to.kind == AirArg_Index;
    }
    kind.canSwap = Air_isValidFormOf(kind.swap, AirArg_Tmp, AirArg_Tmp);
    if (hasMemory) {
        kind.canSwap &= Air_isValidFormOf(kind.swap, AirArg_Tmp, AirArg_Addr);
        Vector_for(loop, i)
            kind.canSwap &= s->pairs.data[loop->data[i]].width == kind.width;
    }
    if (hasIndex)
        kind.canSwap &= Air_isValidFormOf(kind.swap, AirArg_Tmp, AirArg_Index);
    return kind;
}

static void rotateBySwaps(Shuffler *s, const PairList *loop, SwapKind kind)
{
    AirOpcode move = Air_moveFor(s->bank, kind.width);
    for (uint32_t i = loop->size - 1; i--;) {
        AirArg left = s->pairs.data[loop->data[i]].from, right = s->pairs.data[loop->data[i + 1]].from;
        if (AirArg_isMemory(&left) && AirArg_isMemory(&right)) {
            AirTmp scratch = getScratch(s, 0, findPossibleScratch(s, &left, &right));
            Air_check(scratch, "a shuffle that leaves no register");
            append(s, move, left, tmpArg(scratch));
            append(s, kind.swap, tmpArg(scratch), right);
            append(s, move, tmpArg(scratch), left);
            returnScratch(s, 0, scratch);
            continue;
        }
        if (AirArg_isMemory(&left))
            append(s, kind.swap, right, left);
        else
            append(s, kind.swap, left, right);
    }
    Vector_for(loop, i) {
        const AirShufflePair *pair = &s->pairs.data[loop->data[i]];
        if (pair->width == kind.width)
            continue;
        Air_check(pair->width == Width32 && kind.width == Width64 && AirArg_isTmp(&pair->to), "a rotate of mixed widths");
        append(s, Air_Move32, pair->to, pair->to);
    }
}

static AirTmp findScratchBesideLoop(const Shuffler *s, const PairList *loop)
{
    __auto_type regs = &s->code->regsInPriorityOrder[s->bank];
    Vector_for(regs, i) {
        AirTmp tmp = AirTmp_fromReg(regs->data[i]);
        bool isFree = true;
        Vector_for(loop, k) {
            const AirShufflePair *pair = &s->pairs.data[loop->data[k]];
            isFree &= !AirArg_usesTmp(&pair->from, tmp) && !AirArg_usesTmp(&pair->to, tmp);
        }
        if (isFree)
            return tmp;
    }
    return 0;
}

/// As a shift: the last target is put aside, and the first pair takes its value from there. A ring through all registers leaves none, then the memory itself is the place.
static void rotateByMoves(Shuffler *s, const PairList *loop)
{
    AirTmp scratch = getScratch(s, 0, findScratchBesideLoop(s, loop));
    AirArg rotateSave = scratch ? tmpArg(scratch) : s->scratches[0];
    const AirShufflePair *first = &s->pairs.data[loop->data[0]];
    handleShiftPair(s, &(AirShufflePair){ s->pairs.data[Vector_last(loop)].to, rotateSave, first->width }, 1);
    for (uint32_t i = loop->size; i-- > 1;)
        handleShiftPair(s, &s->pairs.data[loop->data[i]], 1);
    handleShiftPair(s, &(AirShufflePair){ rotateSave, first->to, first->width }, 1);
    if (scratch)
        returnScratch(s, 0, scratch);
}

static void emitShuffle(AirCode *c, const AirShufflePair *pairs, uint32_t count, const AirArg scratches[2], Bank bank, bool onlyThisBank, B3Value *origin, AirInsertionSet *into, uint32_t at, uint32_t phase)
{
    Arena arena;
    Arena_begin(&arena);
    Shuffler s = { .code = c, .arena = &arena, .origin = origin, .bank = bank, .scratches = { scratches[0], scratches[1] } };
    s.conservativeMove = Air_moveFor(bank, bank == FP && c->proc->usesSIMD ? Width128 : Width64);
    for (uint32_t i = 0; i < count; i++) {
        if (AirArg_equals(&pairs[i].from, &pairs[i].to) || (onlyThisBank && AirShufflePair_bank(&pairs[i]) != bank))
            continue;
        Air_check((AirArg_isSomeImm(&pairs[i].from) || AirArg_isBank(&pairs[i].from, bank)) && AirArg_isBank(&pairs[i].to, bank) && (AirArg_isTmp(&pairs[i].to) || AirArg_isMemory(&pairs[i].to)), "a pair of another bank");
        Vector_append(&arena, &s.pairs, pairs[i]);
    }

    uint32_t *source = Arena_allocate(&arena, (s.pairs.size + 1) * sizeof *source), *target = Arena_allocate(&arena, (s.pairs.size + 1) * sizeof *target);
    uint32_t *nextPair = Arena_allocate(&arena, (s.pairs.size + 1) * sizeof *nextPair);
    Vector_for(&s.pairs, i) {
        source[i] = placeOf(&s, &s.pairs.data[i].from);
        target[i] = placeOf(&s, &s.pairs.data[i].to);
        nextPair[i] = nothing;
        Place *place = &s.places.data[source[i]];
        if (place->isMapped)
            nextPair[place->last] = i;
        else
            place->first = i;
        place->last = i;
        place->isMapped = true;
    }

    Vector(PairList) shifts = { 0 };
    Vector(Rotate) rotates = { 0 };
    PairList worklist = { 0 };
    uint32_t visit = 0, *pairInto = Arena_allocate(&arena, (s.places.size + 1) * sizeof *pairInto);
    memset(pairInto, 0xff, s.places.size * sizeof *pairInto);
    Vector_for(&s.pairs, begin) {
        uint32_t originalSource = source[begin];
        if (!s.places.data[originalSource].isMapped)
            continue;
        PairList current = { 0 };
        visit++;
        s.places.data[originalSource].visit = visit;
        Vector_append(&arena, &worklist, originalSource);
        while (worklist.size) {
            Place *place = &s.places.data[Vector_takeLast(&worklist)];
            if (!place->isMapped) {
                if (place->shift != nothing) {
                    PairList *tail = &shifts.data[place->shift];
                    Vector_for(tail, i)
                        Vector_append(&arena, &current, tail->data[i]);
                    tail->size = 0;
                    place->shift = nothing;
                }
                continue;
            }
            place->isMapped = false;
            for (uint32_t i = place->first; i != nothing; i = nextPair[i]) {
                Vector_append(&arena, &current, i);
                Place *to = &s.places.data[target[i]];
                if (to->visit != visit) {
                    to->visit = visit;
                    Vector_append(&arena, &worklist, target[i]);
                }
            }
        }

        Vector_for(&current, i)
            pairInto[target[current.data[i]]] = current.data[i];
        if (pairInto[originalSource] == nothing) {
            Vector_for(&current, i)
                pairInto[target[current.data[i]]] = nothing;
            s.places.data[originalSource].shift = shifts.size;
            Vector_append(&arena, &shifts, current);
            continue;
        }

        Rotate rotate = { 0 };
        for (uint32_t place = originalSource; pairInto[place] != nothing;) {
            uint32_t pair = pairInto[place];
            pairInto[place] = nothing;
            Vector_append(&arena, &rotate.loop, pair);
            place = source[pair];
        }
        for (uint32_t i = 0, k = rotate.loop.size; i + 1 < k; i++) {
            uint32_t pair = rotate.loop.data[i];
            rotate.loop.data[i] = rotate.loop.data[--k];
            rotate.loop.data[k] = pair;
        }
        Vector_for(&current, i) {
            uint32_t *pair = &pairInto[target[current.data[i]]];
            if (*pair != nothing)
                Vector_append(&arena, &rotate.fringe, *pair);
            *pair = nothing;
        }
        Vector_append(&arena, &rotates, rotate);
    }

    Vector_for(&shifts, i) {
        if (shifts.data[i].size && AirArg_isTmp(lastTarget(&s, &shifts.data[i])))
            handleShiftAndUpdateScratch(&s, &shifts.data[i]);
        commitResult(&s);
    }
    Vector_for(&shifts, i) {
        if (shifts.data[i].size && !AirArg_isTmp(lastTarget(&s, &shifts.data[i])))
            handleShiftAndUpdateScratch(&s, &shifts.data[i]);
        commitResult(&s);
    }
    Vector_for(&rotates, i) {
        const Rotate *rotate = &rotates.data[i];
        handleShift(&s, &rotate->fringe);
        SwapKind kind = swapFor(&s, &rotate->loop);
        if (kind.canSwap)
            rotateBySwaps(&s, &rotate->loop, kind);
        else
            rotateByMoves(&s, &rotate->loop);
        commitResult(&s);
    }

    for (uint32_t i = s.packs.size; i--;) {
        for (uint32_t k = i ? s.packs.data[i - 1] : 0; k < s.packs.data[i]; k++)
            AirInsertionSet_insertInst(into, at, phase, s.result.data[k]);
    }
    Arena_end(&arena);
}

void Air_emitShuffle(AirCode *c, const AirShufflePair *pairs, uint32_t count, const AirArg scratch[2], Bank bank, B3Value *origin, AirInsertionSet *into, uint32_t at, uint32_t phase)
{
    emitShuffle(c, pairs, count, scratch, bank, false, origin, into, at, phase);
}

void Air_emitShuffleOfBothBanks(AirCode *c, const AirShufflePair *pairs, uint32_t count, const AirArg gpScratch[2], const AirArg fpScratch[2], B3Value *origin, AirInsertionSet *into, uint32_t at,
    uint32_t phase)
{
    emitShuffle(c, pairs, count, gpScratch, GP, true, origin, into, at, phase);
    emitShuffle(c, pairs, count, fpScratch, FP, true, origin, into, at, phase);
}
