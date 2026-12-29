/// For tests: walks all ways through the code and asks whether each value lies where the operation that reads it looks for it. It knows nothing of how the
/// places were chosen, only what each operation writes, what a call destroys, and that the registers which a call on a rare way keeps are written again behind its results.
#ifdef B2_VERIFIES
typedef struct B2Check {
    B2 *b;
    const uint32_t *uses;
    uint32_t places;
    bool says;
    uint32_t wrong;
    /// The first place where a value was missing, and which.
    int place;
    B2V missing;
} B2Check;

enum { B2_ANY_VALUE = UINT32_MAX };

static void b2_look_for(B2Check *c, const uint32_t *held, B2V v, uint32_t i, const char *what)
{
    if (v <= B2_FRAME || b2_is_constant(v) || !c->says)
        return;
    int place = c->b->place[v];
    if (place == B2_FOLDED)
        return;
    if (place < 0 || (held[place] != v && held[place] != B2_ANY_VALUE)) {
        if (!c->wrong)
            c->place = place, c->missing = v;
        if (c->wrong++ < 5)
            fprintf(stderr, "verify: operation %u (%d) reads %u as %s, which should be at %d, where %d is\n", i, c->b->ops[i].op, v, what, place, place < 0 ? -1 : (int)held[place]);
    }
}

/// A constant that goes where 32 bits are taken with zeros above them has to have these zeros (B2_I32).
static void b2_look_above(B2Check *c, B2V v, uint32_t i)
{
    if (!c->says || !b2_is_constant(v) || (uint64_t)b2_value_of(c->b, v) <= UINT32_MAX)
        return;
    if (c->wrong++ < 5)
        fprintf(stderr, "verify: operation %u (%d) takes the constant %llx for one of 32 bits\n", i, c->b->ops[i].op, (unsigned long long)b2_value_of(c->b, v));
}

static void b2_follow_block(B2Check *c, uint32_t k, uint32_t *held)
{
    B2 *b = c->b;
    for (uint32_t i = b->blocks[k].first; i < b->blocks[k].end; i++) {
        const B2Op *op = &b->ops[i];
        if (op->op == B2_NOP)
            continue;
        if (op->op == B2_ZEXT)
            b2_look_above(c, op->a, i);
        if (op->op == B2_SET) {
            uint32_t end = i;
            for (; end < b->blocks[k].end && (b->ops[end].op == B2_SET || b->ops[end].op == B2_NOP); end++)
                if (b->ops[end].op == B2_SET && b->place[b->ops[end].a] >= 0)
                    b2_look_for(c, held, b->ops[end].b, end, "the source of a move");
            for (uint32_t set = i; set < end; set++)
                if (b->ops[set].op == B2_SET && b->ops[b->ops[set].a].type == B2_I32)
                    b2_look_above(c, b->ops[set].b, set);
            for (; i < end; i++)
                if (b->ops[i].op == B2_SET && b->place[b->ops[i].a] >= 0)
                    held[b->place[b->ops[i].a]] = b->ops[i].a;
            i--;
            continue;
        }
        if (op->op == B2_CALL) {
            b2_look_for(c, held, op->a, i, "the function");
            for (uint32_t n = 0; n < op->c; n++)
                b2_look_for(c, held, b->args[op->b + n], i, "an argument");
            if (!op->scale)
                for (int r = 0; r < 32; r++)
                    if (!(B2_SURVIVES >> r & 1))
                        held[r] = 0;
            for (int r = 0; r < 32 && op->scale; r++)
                if (!(B2_SURVIVES >> r & 1) && !(b->saves[i] >> r & 1))
                    held[r] = 0;
        } else if (op->op != B2_PHI && op->op != B2_PARAM && op->op != B2_JMP && op->op != B2_LDD && op->op != B2_WHERE && op->op != B2_BOTTOM && op->op != B2_RESULT2) {
            const bool folds = i > 2 && b->place[i - 1] == B2_FOLDED && op->a == i - 1;
            if (folds) {
                b2_look_for(c, held, b->ops[i - 1].a, i, "a base");
                b2_look_for(c, held, b->ops[i - 1].b, i, "an index");
            } else if (b->place[i] != B2_FOLDED || op->op != B2_LD) {
                b2_look_for(c, held, op->a, i, "a");
            }
            if (op->op != B2_BRDEC && !(op->op == B2_LD && b->place[i] == B2_FOLDED))
                b2_look_for(c, held, op->b, i, "b");
            if (op->op == B2_ST)
                b2_look_for(c, held, op->c, i, "c");
        }
        if (op->op == B2_PHI) {
            if (b->place[i] >= 0)
                b2_look_for(c, held, i, i, "a phi");
        } else if (b2_gives(op->op) && b->place[i] >= 0) {
            const uint32_t call = op->op == B2_RESULT2 ? i - 1 : i;
            const bool is_written_over = b->ops[call].op == B2_CALL && b->place[i] < B2_SPILL && b->saves[call] >> b->place[i] & 1;
            held[b->place[i]] = is_written_over ? 0 : i;
        }
        if (b2_can_exit(op))
            for (uint32_t n = 0; n < b->exits[op->d].count; n++)
                b2_look_for(c, held, b->lines[b->exits[op->d].first + n].v, i, "a value for an exit");
    }
}

static void b2_verify(B2 *b)
{
    B2Check check = { .b = b, .places = B2_SPILL + b->spills, .place = -1 }, *c = &check;
    const size_t size = check.places * sizeof(uint32_t);
    uint32_t *begin = malloc(b->block_count * size), *held = malloc(size);
    if (!begin || !held) {
        free(begin);
        free(held);
        b->failed = true;
        return;
    }
    memset(begin, 0xff, b->block_count * size);
    if (b->begun_count)
        memset(begin + b->beguns[0] * check.places, 0, size);
    for (bool changed = true; changed || !c->says;) {
        c->says = !changed;
        changed = false;
        for (uint32_t n = 0; n < b->begun_count; n++) {
            const uint32_t k = b->beguns[n];
            memcpy(held, begin + k * check.places, size);
            b2_follow_block(c, k, held);
            const B2Op *op = &b->ops[b->blocks[k].end - 1];
            const uint32_t to[2] = { op->d, op->c };
            const int ways = op->op == B2_JMP ? 1 : op->op == B2_BR || op->op == B2_BRDEC ? 2 : 0;
            for (int w = 0; w < ways; w++)
                for (uint32_t p = 0; p < check.places; p++) {
                    uint32_t *at = &begin[to[w] * check.places + p];
                    const uint32_t met = *at == B2_ANY_VALUE ? held[p] : *at == held[p] || held[p] == B2_ANY_VALUE ? *at : 0;
                    if (met != *at) {
                        *at = met;
                        changed = true;
                    }
                }
        }
        if (c->says)
            break;
    }
    for (uint32_t n = 0; c->wrong && c->place >= 0 && n < b->begun_count; n++) {
        const uint32_t k = b->beguns[n];
        memcpy(held, begin + k * check.places, size);
        const uint32_t before = held[c->place];
        c->says = false;
        b2_follow_block(c, k, held);
        const B2Op *op = &b->ops[b->blocks[k].end - 1];
        const uint32_t to[2] = { op->d, op->c };
        const int ways = op->op == B2_JMP ? 1 : op->op == B2_BR || op->op == B2_BRDEC ? 2 : 0;
        for (int w = 0; w < ways; w++)
            if ((before == c->missing || held[c->place] == c->missing) != (begin[to[w] * check.places + c->place] == c->missing))
                fprintf(stderr, "verify: %u at %d: block %u begins with %d, ends with %d, block %u behind it begins with %d\n", c->missing, c->place, k, (int)before, (int)held[c->place], to[w], (int)begin[to[w] * check.places + c->place]);
    }
    free(begin);
    free(held);
    b->is_wrong = c->wrong != 0;
}
#endif
