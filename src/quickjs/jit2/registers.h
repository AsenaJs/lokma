/// Which value lies where. Linear scan: each value has one place for its whole life, from the operation that writes it to the last one that uses it or
/// to the end of the last loop that does, a register if one is free for that long, else a place in the frame. When there are too few registers the one
/// that is used least in its time goes.
///
/// Places are 0 to 15 for registers, 16 to 31 for those of numbers with a fraction, and from B2_SPILL on the frame. B2_NOWHERE is a value that nobody
/// reads, B2_FOLDED one that is read from memory by the operation behind it.

enum { B2_NOWHERE = -1, B2_FOLDED = -2, B2_SPILL = 32 };

/// A loop goes from the operation `first` to `end`. `around` is the number of the loop around it plus one.
typedef struct B2Loop {
    uint32_t first, end, around, depth;
} B2Loop;

typedef struct B2Scan {
    B2 *b;
    B2Loop loops[64];
    uint32_t loop_count;
    uint32_t in_loop;
    uint32_t *calls;
    uint32_t call_count, call_size;
} B2Scan;

/// Positions count in halves: an operation reads at 2i, writes at 2i + 1, and its exit reads at 2i + 2.
static void b2_use(B2Scan *s, B2V v, uint32_t i, uint32_t half)
{
    B2 *b = s->b;
    uint32_t end = 2 * i + half;
    if (v <= B2_FRAME || b2_is_constant(v))
        return;
    float weight = 1;
    for (uint32_t l = s->in_loop; l; l = s->loops[l - 1].around) {
        weight *= 8;
        if (v < s->loops[l - 1].first && end < 2 * s->loops[l - 1].end)
            end = 2 * s->loops[l - 1].end;
    }
    if (end > b->end[v])
        b->end[v] = end;
    b->weight[v] += half ? weight / 16 : weight;
}

static void b2_find_loops(B2Scan *s)
{
    B2 *b = s->b;
    for (uint32_t k = 0; k < b->block_count; k++) {
        const B2Block *block = &b->blocks[k];
        if (!block->is_begun || block->end == 0)
            continue;
        const B2Op *op = &b->ops[block->end - 1];
        uint32_t targets[2] = { op->d, op->op == B2_BR || op->op == B2_BRDEC ? op->c : (uint32_t)op->d };
        if (op->op != B2_JMP && op->op != B2_BR && op->op != B2_BRDEC)
            continue;
        for (int i = 0; i < 2; i++) {
            const B2Block *to = &b->blocks[targets[i]];
            uint32_t j = 0;
            if (to->first >= block->end)
                continue;
            while (j < s->loop_count && s->loops[j].first != to->first)
                j++;
            if (j == countof(s->loops)) {
                b->failed = true;
                return;
            }
            if (j == s->loop_count)
                s->loops[s->loop_count++] = (B2Loop){ .first = to->first };
            if (block->end > s->loops[j].end)
                s->loops[j].end = block->end;
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (uint32_t i = 0; i < s->loop_count; i++)
            for (uint32_t j = 0; j < s->loop_count; j++)
                if (s->loops[i].first < s->loops[j].first && s->loops[j].first < s->loops[i].end && s->loops[j].end > s->loops[i].end) {
                    s->loops[i].end = s->loops[j].end;
                    changed = true;
                }
    }
    for (uint32_t i = 0; i < s->loop_count; i++) {
        uint32_t best = 0;
        for (uint32_t j = 0; j < s->loop_count; j++)
            if (s->loops[j].first < s->loops[i].first && s->loops[i].end <= s->loops[j].end && (!best || s->loops[j].first > s->loops[best - 1].first))
                best = j + 1;
        s->loops[i].around = best;
    }
}

static uint32_t b2_loop_of(const B2Scan *s, uint32_t i)
{
    uint32_t best = 0;
    for (uint32_t j = 0; j < s->loop_count; j++)
        if (s->loops[j].first <= i && i < s->loops[j].end && (!best || s->loops[j].first > s->loops[best - 1].first))
            best = j + 1;
    return best;
}

/// Takes out the pure operations that nobody needs, from the last to the first, and counts uses.
static void b2_drop_unused(B2 *b, uint32_t *uses)
{
    memset(uses, 0, b->op_count * sizeof(uint32_t));
#define B2_COUNT(v) do { B2V v_ = (v); if (v_ > B2_FRAME && !b2_is_constant(v_)) uses[v_]++; } while (0)
    for (uint32_t round = 0; round < 2; round++) {
        if (round) {
            memset(uses, 0, b->op_count * sizeof(uint32_t));
        }
        for (uint32_t i = b->op_count; i-- > 2;) {
            B2Op *op = &b->ops[i];
            if (op->op == B2_NOP)
                continue;
            if (op->op == B2_SET) {
                if (round && !(uses[op->a] || b->end[op->a])) {
                    op->op = B2_NOP;
                    continue;
                }
                if (round || op->a != op->b)
                    B2_COUNT(op->b);
                continue;
            }
            if (b2_is_pure(op->op) && op->op != B2_PHI && op->op != B2_RESULT2 && !uses[i]) {
                op->op = B2_NOP;
                continue;
            }
            switch (op->op) {
            case B2_CALL:
                B2_COUNT(op->a);
                for (uint32_t k = 0; k < op->c; k++)
                    B2_COUNT(b->args[op->b + k]);
                break;
            case B2_ST: B2_COUNT(op->a); B2_COUNT(op->b); B2_COUNT(op->c); break;
            case B2_ADDM: case B2_BRDEC: B2_COUNT(op->a); break;
            case B2_PHI: case B2_PARAM: case B2_JMP: case B2_LDD: case B2_WHERE: case B2_BOTTOM: case B2_RESULT2: break;
            default: B2_COUNT(op->a); B2_COUNT(op->b); break;
            }
            if (b2_can_exit(op)) {
                const B2Exit *exit = &b->exits[op->d];
                for (uint32_t k = 0; k < exit->count; k++)
                    B2_COUNT(b->lines[exit->first + k].v);
            }
        }
        if (!round)
            for (uint32_t i = 2; i < b->op_count; i++)
                b->end[i] = b->ops[i].op == B2_PHI ? uses[i] : 0;
    }
#undef B2_COUNT
}

/// Whether the operation at `i` can read the value of the load in front of it straight from memory.
static bool b2_folds(const B2 *b, uint32_t i, const uint32_t *uses)
{
    const B2Op *op = &b->ops[i], *load = &b->ops[i - 1];
    if (load->op != B2_LD || uses[i - 1] != 1 || op->a != i - 1)
        return false;
    if (op->op != B2_GUARD && op->op != B2_BR && op->op != B2_SETC)
        return false;
    if (b2_can_exit(op)) {
        const B2Exit *exit = &b->exits[op->d];
        for (uint32_t k = 0; k < exit->count; k++)
            if (b->lines[exit->first + k].v == i - 1)
                return false;
    }
    return (load->cc == B2_M32 && op->type == B2_I32) || (load->cc == B2_M64 && op->type == B2_I64) || (op->cc <= B2_NE && load->cc == B2_M8 && op->type == B2_I32 && b2_is_constant(op->b) && (uint64_t)b2_value_of(b, op->b) < 128)
        || (op->cc <= B2_NE && load->cc == B2_M16 && op->type == B2_I32 && b2_is_constant(op->b) && (uint64_t)b2_value_of(b, op->b) < 32768);
}

static bool b2_crosses_call(const B2Scan *s, uint32_t from, uint32_t to)
{
    uint32_t low = 0, high = s->call_count;
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if (2 * s->calls[middle] + 1 <= from)
            low = middle + 1;
        else
            high = middle;
    }
    return low < s->call_count && 2 * s->calls[low] + 1 < to;
}

static bool b2_allocate(B2 *b)
{
    B2Scan scan = { .b = b }, *s = &scan;
    uint32_t n = b->op_count, *uses = NULL, holder[32] = { 0 }, is_held = 0, soonest = UINT32_MAX;
    uint32_t is_free = B2_REGISTERS | (uint32_t)B2_FLOATS << 16;
    B2V *hints = NULL;

    if (b->failed)
        return false;
    b->end = b->grow(b->opaque, b->end, n * sizeof(uint32_t));
    b->weight = b->grow(b->opaque, b->weight, n * sizeof(float));
    b->place = b->grow(b->opaque, b->place, n * sizeof(int16_t));
    b->saves = b->grow(b->opaque, b->saves, n * sizeof(uint32_t));
    uses = b->grow(b->opaque, NULL, n * sizeof(uint32_t));
    hints = b->grow(b->opaque, NULL, n * sizeof(B2V));
    if (!b->end || !b->weight || !b->place || !b->saves || !uses || !hints) {
        b->failed = true;
        goto done;
    }
    b2_drop_unused(b, uses);
    memset(b->end, 0, n * sizeof(uint32_t));
    memset(b->weight, 0, n * sizeof(float));
    memset(b->saves, 0, n * sizeof(uint32_t));
    memset(hints, 0, n * sizeof(B2V));
    for (uint32_t i = 0; i < n; i++)
        b->place[i] = B2_NOWHERE;
    b2_find_loops(s);
    if (b->failed)
        goto done;
    for (uint32_t i = 2; i < n; i++) {
        const B2Op *op = &b->ops[i];
        s->in_loop = b2_loop_of(s, i);
        if (op->op == B2_NOP || op->op == B2_PHI || op->op == B2_PARAM || op->op == B2_JMP || op->op == B2_LDD || op->op == B2_WHERE || op->op == B2_BOTTOM || op->op == B2_RESULT2)
            continue;
        if (b2_folds(b, i, uses)) {
            b->place[i - 1] = B2_FOLDED;
            const B2Op *load = &b->ops[i - 1];
            b2_use(s, load->a, i, 0);
            b2_use(s, load->b, i, 0);
            b2_use(s, op->b, i, 0);
        } else if (op->op == B2_CALL) {
            b2_use(s, op->a, i, 0);
            for (uint32_t k = 0; k < op->c; k++)
                b2_use(s, b->args[op->b + k], i, 0);
            if (!op->scale) {
                if (!b2_grow(b, (void **)&s->calls, &s->call_size, s->call_count + 1, sizeof(uint32_t)))
                    goto done;
                s->calls[s->call_count++] = i;
            }
        } else if (op->op == B2_SET) {
            b2_use(s, op->b, i, 0);
            if (!b2_is_constant(op->b) && op->b > B2_FRAME && op->a != op->b) {
                if (!hints[op->b])
                    hints[op->b] = op->a;
                if (!hints[op->a])
                    hints[op->a] = op->b;
            }
        } else {
            b2_use(s, op->a, i, 0);
            if (op->op != B2_BRDEC)
                b2_use(s, op->b, i, 0);
            if (op->op == B2_ST)
                b2_use(s, op->c, i, 0);
            if (b2_gives(op->op) && !b2_is_constant(op->a) && op->a > B2_FRAME && op->op != B2_LD)
                hints[i] = op->a;
        }
        if (b2_can_exit(op)) {
            const B2Exit *exit = &b->exits[op->d];
            for (uint32_t k = 0; k < exit->count; k++)
                b2_use(s, b->lines[exit->first + k].v, i, 2);
        }
    }
    for (uint32_t i = 2; i < n; i++) {
        const B2Op *op = &b->ops[i];
        if (soonest <= 2 * i + 1) {
            soonest = UINT32_MAX;
            for (uint32_t held = is_held; held; held &= held - 1) {
                const int r = __builtin_ctz(held);
                if (b->end[holder[r]] <= 2 * i + 1) {
                    holder[r] = 0;
                    is_held &= ~(1u << r);
                    is_free |= 1u << r;
                } else {
                    soonest = min_uint32(soonest, b->end[holder[r]]);
                }
            }
        }
        if (op->op == B2_CALL && op->scale) {
            b->saves[i] = is_held & ~B2_SURVIVES;
        }
        if (!b2_gives(op->op) || b->place[i] == B2_FOLDED || b->end[i] <= 2 * i + 1)
            continue;
        uint32_t wanted = b2_class(op) == B2_F64 ? (uint32_t)B2_FLOATS << 16 : B2_REGISTERS;
        if (b2_crosses_call(s, 2 * i + 1, b->end[i]))
            wanted &= B2_SURVIVES;
        uint32_t usable = wanted & is_free;
        int r = -1;
        if (usable) {
            int16_t liked = hints[i] ? b->place[hints[i]] : B2_NOWHERE;
            if (op->op == B2_PARAM && usable >> b2_param_registers[op->d] & 1)
                r = b2_param_registers[op->d];
            else if (liked >= 0 && liked < 32 && usable >> liked & 1)
                r = liked;
            else if (usable & ~B2_SURVIVES)
                r = __builtin_ctz(usable & ~B2_SURVIVES);
            else
                r = __builtin_ctz(usable & b->used ? usable & b->used : usable);
        } else {
            float mine = b->weight[i] / (b->end[i] - 2 * i), least = mine;
            for (int k = 0; k < 32; k++) {
                if (!(wanted >> k & 1) || !holder[k])
                    continue;
                float its = b->weight[holder[k]] / (b->end[holder[k]] - 2 * holder[k]);
                if (its < least) {
                    least = its;
                    r = k;
                }
            }
            if (r >= 0) {
                b->place[holder[r]] = B2_SPILL + b->spills++;
                b->saves[op->op == B2_RESULT2 ? i - 1 : i] &= ~(1u << r);
            }
        }
        if (r < 0) {
            b->place[i] = B2_SPILL + b->spills++;
            continue;
        }
        b->place[i] = r;
        holder[r] = i;
        is_held |= 1u << r;
        soonest = min_uint32(soonest, b->end[i]);
        is_free &= ~(1u << r);
        b->used |= 1u << r;
    }
    if (b->spills > 4000)
        b->failed = true;
done:
    if (uses)
        b->grow(b->opaque, uses, 0);
    if (hints)
        b->grow(b->opaque, hints, 0);
    if (s->calls)
        b->grow(b->opaque, s->calls, 0);
    return !b->failed;
}
