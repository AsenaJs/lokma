/// Random flow graphs for the unit back.c, which includes this: up to 24 blocks and 40 variables that live all the way. Several ways go back into one block, loops are entered in
/// the middle, and in most graphs the registers do not suffice. The operations in the blocks are those of back.c.
enum { MOST_BLOCKS = 24, MOST_VARS = 40, FREE_AT = 8 * (WHOLES + FRACTIONS) };
/// `pred` and `pred_way` say from which block a way comes, and which of its two it is. `back` is a block whose second way goes back. A block that `assigns` a variable gives it a
/// new value.
typedef struct Graph {
    int blocks, vars;
    uint8_t type[MOST_VARS];
    int ways[MOST_BLOCKS], to[MOST_BLOCKS][2], preds[MOST_BLOCKS], pred[MOST_BLOCKS][64], pred_way[MOST_BLOCKS][64];
    bool back[MOST_BLOCKS], assigns[MOST_BLOCKS][MOST_VARS];
} Graph;

/// The value that stands for `s`: a phi whose ways all bring the same is none.
static int root(const int *same, int s)
{
    while (same[s] != s)
        s = same[s];
    return s;
}

/// The program with this number. Each block but the last has one way on or two, forwards or back. A way back takes one from a counter in memory that all of them share, so the
/// program ends. A way from a block with two of them into a block with several gets a block of its own, where the values for the phis are set.
static void make_graph(Maker *m, uint64_t number)
{
    static Graph g;
    B2 *b = &m->b;
    memset(&g, 0, sizeof(g));
    m->state = number * 0x1234567;
    m->is_straight = false;
    m->count = 0;
    m->depth = 9;
    m->left = 100000;
    g.blocks = 3 + below(m, MOST_BLOCKS - 3);
    g.vars = 3 + below(m, below(m, 2) ? MOST_VARS - 3 : 10);
    for (int v = 0; v < g.vars; v++)
        g.type[v] = below(m, 5) == 0 ? B2_F64 : below(m, 2);
    int last = g.blocks - 1;
    for (int i = 1; i < last; i++) {
        int p;
        do
            p = below(m, 3) ? max_int(0, i - 1 - below(m, 3)) : below(m, i);
        while (g.ways[p] == 2);
        g.to[p][g.ways[p]++] = i;
    }
    for (int i = 0; i < last; i++) {
        if (g.ways[i] == 2)
            continue;
        if (i && below(m, 2)) {
            if (!g.ways[i])
                g.to[i][g.ways[i]++] = below(m, 2) ? last : i + 1 + below(m, last - i);
            g.to[i][g.ways[i]++] = 1 + below(m, i);
            g.back[i] = true;
        } else if (!g.ways[i] || below(m, 2)) {
            g.to[i][g.ways[i]++] = i + 1 + below(m, last - i);
        }
        if (g.ways[i] == 2 && g.to[i][0] == g.to[i][1])
            g.ways[i] = 1, g.back[i] = false;
    }
    for (int i = 0; i < last; i++)
        for (int w = 0; w < g.ways[i]; w++) {
            int t = g.to[i][w];
            g.pred[t][g.preds[t]] = i;
            g.pred_way[t][g.preds[t]++] = w;
        }
    static int same[MOST_BLOCKS * MOST_VARS * 2 + MOST_VARS], in[MOST_BLOCKS][MOST_VARS], out[MOST_BLOCKS][MOST_VARS];
    static B2V value[MOST_BLOCKS * MOST_VARS * 2 + MOST_VARS];
    const int symbols = g.blocks * g.vars * 2 + g.vars;
    for (int s = 0; s < symbols; s++)
        same[s] = s;
#define PHI(k, v) (g.vars + ((k) * g.vars + (v)) * 2)
    for (int k = 0; k < g.blocks; k++)
        for (int v = 0; v < g.vars; v++) {
            g.assigns[k][v] = below(m, 4) == 0;
            in[k][v] = k == 0 ? v : g.preds[k] > 1 ? PHI(k, v) : out[g.pred[k][0]][v];
            out[k][v] = g.assigns[k][v] ? PHI(k, v) + 1 : in[k][v];
        }
    for (bool changed = true; changed;) {
        changed = false;
        for (int k = 1; k < g.blocks; k++)
            for (int v = 0; g.preds[k] > 1 && v < g.vars; v++) {
                int p = PHI(k, v), one = -1;
                if (root(same, p) != p)
                    continue;
                bool many = false;
                for (int e = 0; e < g.preds[k]; e++) {
                    int o = root(same, out[g.pred[k][e]][v]);
                    if (o == p)
                        continue;
                    if (one >= 0 && one != o)
                        many = true;
                    one = o;
                }
                if (!many && one >= 0)
                    same[p] = one, changed = true;
            }
    }
    b2_reset(b);
    b->frame_bytes = 8 * FRAME_SLOTS;
    uint32_t ids[MOST_BLOCKS], splits[MOST_BLOCKS][2];
    static uint32_t sets[MOST_BLOCKS][64][MOST_VARS];
    for (int k = 0; k < g.blocks; k++)
        ids[k] = b2_new_block(b, k && below(m, 4) == 0);
    for (int k = 0; k < g.blocks; k++)
        for (int w = 0; w < g.ways[k]; w++)
            splits[k][w] = g.ways[k] == 2 && g.preds[g.to[k][w]] > 1 ? b2_new_block(b, below(m, 4) == 0) : UINT32_MAX;
    b2_begin(b, ids[0]);
    B2V params[6];
    m->memory = params[0] = b2_emit(b, (B2Op){ .op = B2_PARAM, .type = B2_I64, .d = 0 });
    for (int i = 1; i < 6; i++)
        params[i] = b2_emit(b, (B2Op){ .op = B2_PARAM, .type = B2_I64, .d = i });
    for (int i = 0; i < FRAME_SLOTS; i++)
        b2_store(b, B2_M64, B2_FRAME, -B2_KEPT_BYTES - 8 * (1 + i), b2_constant(b, i * 77));
    b2_store(b, B2_M32, m->memory, FREE_AT, b2_constant(b, 1 + below(m, 40)));
    for (int v = 0; v < g.vars; v++)
        value[v] = b2_load(b, g.type[v] == B2_F64 ? B2_MF64 : g.type[v] == B2_I64 ? B2_M64 : B2_M32, m->memory, g.type[v] == B2_F64 ? 8 * (WHOLES + v % FRACTIONS) : 8 * (v % WHOLES));
    for (int k = 0; k < g.blocks; k++) {
        if (k)
            b2_begin(b, ids[k]);
        if (g.preds[k] > 1)
            for (int v = 0; v < g.vars; v++) {
                int p = PHI(k, v);
                if (same[p] != p)
                    continue;
                value[p] = b2_emit(b, (B2Op){ .op = B2_PHI, .type = g.type[v] });
                for (int e = 0; e < g.preds[k]; e++)
                    if (g.pred[k][e] < k)
                        b->ops[sets[k][e][v]].a = value[p];
            }
        m->count = 0;
        for (int i = 1; i < 6; i++)
            keep(m, params[i], B2_I64, true);
        for (int v = 0; v < g.vars; v++)
            keep(m, value[root(same, in[k][v])], g.type[v], false);
        make_statements(m, below(m, 7));
        for (int v = 0; v < g.vars; v++)
            if (g.assigns[k][v]) {
                B2V made = pick_value(m, g.type[v]);
                if (b2_is_constant(made) || below(m, 2))
                    made = g.type[v] == B2_F64 ? b2_two(b, B2_FADD, B2_F64, pick(m, B2_F64), pick(m, B2_F64)) : b2_two(b, B2_ADD, g.type[v], pick(m, g.type[v]), pick(m, g.type[v]));
                value[PHI(k, v) + 1] = made;
            }
        if (k == last) {
            for (int v = 0; v < g.vars; v++)
                b2_store(b, g.type[v] == B2_F64 ? B2_MF64 : g.type[v] == B2_I64 ? B2_M64 : B2_M32, m->memory, g.type[v] == B2_F64 ? 8 * (WHOLES + v % FRACTIONS) : 8 * (v % WHOLES), value[root(same, out[k][v])]);
            b2_finish(b, (B2Op){ .op = B2_RET, .a = pick(m, B2_I64), .b = pick(m, B2_I32) });
            continue;
        }
        uint32_t goes[2];
        for (int w = 0; w < g.ways[k]; w++)
            goes[w] = splits[k][w] != UINT32_MAX ? splits[k][w] : ids[g.to[k][w]];
        if (g.ways[k] == 2 && g.back[k])
            b2_finish(b, (B2Op){ .op = B2_BRDEC, .type = B2_I32, .a = m->memory, .b = FREE_AT, .c = goes[0], .d = goes[1] });
        else if (g.ways[k] == 2) {
            const Question q = make_question(m);
            b2_branch(b, q.type, q.cc, q.a, q.b, goes[0], goes[1]);
        }
        for (int w = 0; w < g.ways[k]; w++) {
            const int t = g.to[k][w];
            if (g.ways[k] == 2) {
                if (splits[k][w] == UINT32_MAX)
                    continue;
                b2_begin(b, splits[k][w]);
            }
            int e = 0;
            while (g.pred[t][e] != k || g.pred_way[t][e] != w)
                e++;
            if (g.preds[t] > 1)
                for (int v = 0; v < g.vars; v++)
                    if (same[PHI(t, v)] == PHI(t, v))
                        sets[t][e][v] = b2_emit(b, (B2Op){ .op = B2_SET, .a = t <= k ? value[PHI(t, v)] : 0, .b = value[root(same, out[k][v])] });
            b2_jump(b, ids[t]);
        }
    }
}
#undef PHI
