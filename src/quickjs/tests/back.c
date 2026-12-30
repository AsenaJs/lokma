/// The back end of the second compiler by itself (jit2/back.h). There is no JavaScript in this program, and no engine: random lists of operations are run by a small
/// interpreter and as machine code, and both have to leave the same behind: what comes back, the memory, and at every exit the values that it names.
///
///     back [first] [count]     the programs from `first` on, of which each is made out of its number alone, and a third as many flow graphs (back/graphs.h)
#include "../engine/cutils.h"
#include "../engine/libregexp.h"
#include <math.h>

/// `run.sh` links every unit with the regular expressions, which want these of the engine. Nobody calls them here.
bool lre_check_stack_overflow(void *opaque, size_t size) { abort(); }
int lre_check_timeout(void *opaque) { abort(); }
void *lre_realloc(void *opaque, void *block, size_t size) { abort(); }
const uint64_t *lre_hash_key(void *opaque) { abort(); }
#define B2_VERIFIES
#include "../jit2/back.h"

#if (defined(__x86_64__) && defined(__linux__)) || (defined(__aarch64__) && (defined(__linux__) || defined(__APPLE__)))
#if defined(__aarch64__) || defined(B2_SIMULATES)
/// Some programs are written as if they were too long for jumps with a condition.
static uint32_t longest_near = UINT32_MAX;
#define B2_NEAR_BYTES longest_near
#include "../jit2/arm64.h"
#else
#include "../jit2/x64.h"
#endif
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

static int checks, failures;
static uint64_t program;
#define CHECK(condition) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: %s, program %llu\n", __FILE__, __LINE__, #condition, (unsigned long long)program); } } while (0)

static void *grow(void *opaque, void *block, size_t size)
{
    if (size)
        return realloc(block, size);
    free(block);
    return NULL;
}

/// What B2_F2L makes of a NaN.
#if defined(__aarch64__) || defined(B2_SIMULATES)
#define OF_A_NAN 0
#else
#define OF_A_NAN (uint64_t)INT64_MIN
#endif

/// The memory that a program works on: whole numbers, numbers with a fraction, and counters of loops.
enum { WHOLES = 32, FRACTIONS = 16, COUNTERS = 16, SLOTS = WHOLES + FRACTIONS + COUNTERS, FRAME_SLOTS = 8, LARGE_FRAME = 40000, DATA = 16, INPUTS = 3 };
/// The numbers beside the code. The first ones are the addresses of the functions.
static uint64_t data[DATA];

/// What a C function may leave behind in the registers that belong to it.
#ifdef __aarch64__
#define TRASH() __asm__ volatile( \
    "mov x0, #0x5555555555555555\n mov x1, x0\n mov x2, x0\n mov x3, x0\n mov x4, x0\n mov x5, x0\n mov x6, x0\n mov x7, x0\n mov x8, x0\n mov x9, x0\n mov x10, x0\n mov x11, x0\n" \
    "mov x12, x0\n mov x13, x0\n mov x14, x0\n mov x15, x0\n mov x16, x0\n mov x17, x0\n" \
    "dup v0.2d, x0\n dup v1.2d, x0\n dup v2.2d, x0\n dup v3.2d, x0\n dup v4.2d, x0\n dup v5.2d, x0\n dup v6.2d, x0\n dup v7.2d, x0\n" \
    "dup v16.2d, x0\n dup v17.2d, x0\n dup v18.2d, x0\n dup v19.2d, x0\n dup v20.2d, x0\n dup v21.2d, x0\n dup v22.2d, x0\n dup v23.2d, x0\n" \
    "dup v24.2d, x0\n dup v25.2d, x0\n dup v26.2d, x0\n dup v27.2d, x0\n dup v28.2d, x0\n dup v29.2d, x0\n dup v30.2d, x0\n dup v31.2d, x0\n cmn x0, x0\n" \
    ::: "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "cc", \
    "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31")
#else
#define TRASH() __asm__ volatile( \
    "movq $0x5a5a5a5a5a5a5a5a, %%rax\n movq %%rax, %%rcx\n movq %%rax, %%rdx\n movq %%rax, %%rsi\n movq %%rax, %%rdi\n movq %%rax, %%r8\n movq %%rax, %%r9\n movq %%rax, %%r10\n movq %%rax, %%r11\n" \
    "movq %%rax, %%xmm0\n movq %%rax, %%xmm1\n movq %%rax, %%xmm2\n movq %%rax, %%xmm3\n movq %%rax, %%xmm4\n movq %%rax, %%xmm5\n movq %%rax, %%xmm6\n movq %%rax, %%xmm7\n" \
    "movq %%rax, %%xmm8\n movq %%rax, %%xmm9\n movq %%rax, %%xmm10\n movq %%rax, %%xmm11\n movq %%rax, %%xmm12\n movq %%rax, %%xmm13\n movq %%rax, %%xmm14\n movq %%rax, %%xmm15\n" \
    ::: "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15")
#endif

static B2_CALLED no_inline uint64_t mixes(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f)
{
    uint64_t all = ((((a * 31 + b) * 31 + c) * 31 + d) * 31 + e) * 31 + f;
    TRASH();
    return all;
}
static B2_CALLED no_inline B2Pair gives_two(uint64_t a, uint64_t b)
{
    TRASH();
    return (B2Pair){ a ^ b << 1, b + a * 5 };
}
static B2_CALLED no_inline double gives_fraction(uint64_t a, uint64_t b)
{
    TRASH();
    return (double)(int32_t)a / 8 + (double)(int32_t)b;
}
/// Its caller takes it for a function that gives 32 bits. What stands above them belongs to nobody.
static B2_CALLED no_inline uint64_t gives_half(uint64_t a)
{
    uint64_t all = a * 0x9e3779b97f4a7c15u;
    TRASH();
    return all ^ all >> 32;
}
enum { MIXES, GIVES_TWO, GIVES_FRACTION, GIVES_HALF, FUNCTIONS };
static const int function_args[] = { 6, 2, 2, 1 };

/// What one run has left behind. `log` has the number of each exit that was taken, and the values of its lines.
typedef struct Outcome {
    uint64_t memory[SLOTS], first, second;
    uint64_t log[8192];
    int logged;
    bool has_returned, is_too_long;
} Outcome;

typedef struct Known {
    B2V v;
    uint8_t type;
    /// Whether every bit is known. A NaN out of a sum may have another sign on the other side.
    bool is_exact;
} Known;

typedef struct Maker {
    B2 b;
    uint64_t state;
    Known known[600];
    int count, depth, left;
    B2V memory;
    /// Without branches, exits and loops.
    bool is_straight;
} Maker;

static uint64_t next_random(Maker *m)
{
    uint64_t z = m->state += 0x9e3779b97f4a7c15u;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
    z = (z ^ z >> 27) * 0x94d049bb133111ebu;
    return z ^ z >> 31;
}
static int below(Maker *m, int end) { return (int)(next_random(m) % (uint64_t)end); }
static uint64_t bits_of(double d) { uint64_t bits; memcpy(&bits, &d, 8); return bits; }
static double number_of(uint64_t bits) { double d; memcpy(&d, &bits, 8); return d; }

static B2V make_constant(Maker *m, int type)
{
    static const int64_t wholes[] = { 0, 1, -1, 2, 7, 127, 128, -128, -129, 255, 32767, 32768, INT32_MAX, INT32_MIN, 0x7ffffffe };
    static const int64_t wides[] = { 0x80000000, 0xffffffff, 0x100000000, INT64_MAX, INT64_MIN, 0x123456789abcdef, -0x80000001ll };
    static const double fractions[] = { 0, -0.0, 1, -1.5, 0.1, 2147483647, -2147483648.0, 2147483648.0, 1e300, INFINITY, -INFINITY, 4294967296.5, -0x1p53, 0x1p63, -0x1p63, 0x1.fffffffffffffp62, 0x1.0000000000001p63, -0x1.0000000000001p63, 0x1p64 };
    if (type == B2_F64)
        return b2_constant(&m->b, (int64_t)(below(m, 12) ? bits_of(fractions[below(m, countof(fractions))]) : 0x7ff8000000000000));
    if (type == B2_I32)
        return b2_constant(&m->b, (uint32_t)(below(m, 4) ? wholes[below(m, countof(wholes))] : (int64_t)next_random(m)));
    return b2_constant(&m->b, below(m, 3) ? wholes[below(m, countof(wholes))] : below(m, 2) ? wides[below(m, countof(wides))] : (int64_t)next_random(m));
}

static Known pick_known(Maker *m, int type, bool exact)
{
    for (int tries = 0; m->count && tries < 12; tries++) {
        const int from = below(m, 3) ? max_int(0, m->count - 12) : 0;
        const Known *k = &m->known[from + below(m, m->count - from)];
        if (k->type == type && (k->is_exact || !exact))
            return *k;
    }
    return (Known){ make_constant(m, type), type, true };
}
static B2V pick(Maker *m, int type) { return below(m, 6) ? pick_known(m, type, false).v : make_constant(m, type); }
static B2V pick_value(Maker *m, int type)
{
    const Known k = pick_known(m, type, false);
    return b2_is_constant(k.v) ? m->known[0].type == type ? m->known[0].v : k.v : k.v;
}

static void keep(Maker *m, B2V v, int type, bool is_exact)
{
    if (m->count < countof(m->known))
        m->known[m->count++] = (Known){ v, type, is_exact };
}

static uint32_t make_exit(Maker *m)
{
    const uint32_t exit = b2_new_exit(&m->b, 0, 0, NULL);
    for (int lines = below(m, 7); lines > 0; lines--) {
        const Known k = pick_known(m, below(m, 3), false);
        b2_line(&m->b, k.type, 0, k.v);
    }
    return exit;
}

/// The address of a slot: straight, or with an index that is read from a value.
static B2V make_index(Maker *m)
{
    const B2V low = b2_two(&m->b, B2_AND, B2_I32, pick(m, B2_I32), b2_constant(&m->b, WHOLES - 2));
    return b2_one(&m->b, B2_ZEXT, B2_I64, low);
}

static void make_load(Maker *m)
{
    static const uint8_t types[] = { [B2_M8] = B2_I32, [B2_M8S] = B2_I32, [B2_M16] = B2_I32, [B2_M16S] = B2_I32, [B2_M32] = B2_I32, [B2_M32S] = B2_I64, [B2_M64] = B2_I64, [B2_MF64] = B2_F64, [B2_MF32] = B2_F64 };
    const int width = below(m, 9);
    B2V v;
    if (width == B2_MF64 && below(m, 2))
        v = b2_load(&m->b, width, m->memory, 8 * (WHOLES + below(m, FRACTIONS)));
    else if (width == B2_M64 && below(m, 3) == 0)
        v = b2_load(&m->b, width, B2_FRAME, -B2_KEPT_BYTES - 8 * (1 + below(m, FRAME_SLOTS)));
    else if (below(m, 2))
        v = b2_load(&m->b, width, m->memory, below(m, 8 * WHOLES - 8));
    else
        v = b2_load_at(&m->b, width, m->memory, make_index(m), 1 << below(m, 4), below(m, 8));
    keep(m, v, types[width], width != B2_MF64 && width != B2_MF32);
}

/// Two halves side by side, which a processor may read or write at once.
static void make_pair(Maker *m)
{
    const bool is_frame = below(m, 3) == 0, is_float = !is_frame && below(m, 3) == 0;
    const B2V base = is_frame ? B2_FRAME : m->memory;
    const int at = is_frame ? -B2_KEPT_BYTES - 8 * (2 + below(m, FRAME_SLOTS - 1)) : is_float ? 8 * (WHOLES + below(m, FRACTIONS - 1)) : 8 * below(m, WHOLES - 1);
    const int width = is_float ? B2_MF64 : B2_M64, type = is_float ? B2_F64 : B2_I64;
    if (below(m, 2)) {
        const B2V first = pick(m, type), second = pick(m, type);
        b2_store(&m->b, width, base, at, first);
        b2_store(&m->b, width, base, at + 8, second);
    } else {
        const B2V first = b2_load(&m->b, width, base, at), second = b2_load(&m->b, width, base, at + 8);
        keep(m, first, type, !is_float);
        keep(m, second, type, !is_float);
    }
}

static void make_store(Maker *m)
{
    switch (below(m, 8)) {
    case 6: case 7: make_pair(m); break;
    case 0: b2_store(&m->b, B2_MF64, m->memory, 8 * (WHOLES + below(m, FRACTIONS)), pick(m, B2_F64)); break;
    case 1: b2_store(&m->b, B2_M64, m->memory, 8 * below(m, WHOLES), pick(m, B2_I64)); break;
    case 2: b2_store(&m->b, B2_M64, B2_FRAME, -B2_KEPT_BYTES - 8 * (1 + below(m, FRAME_SLOTS)), pick(m, B2_I64)); break;
    case 3: b2_emit(&m->b, (B2Op){ .op = B2_ADDM, .a = m->memory, .c = b2_constant(&m->b, below(m, 2) ? 1 : below(m, 1000) - 500), .d = 4 * below(m, 2 * WHOLES) }); break;
    case 4: {
        const B2V index = make_index(m);
        b2_emit(&m->b, (B2Op){ .op = B2_ST, .cc = B2_M64, .a = m->memory, .b = index, .c = pick(m, B2_I64), .scale = 8, .d = 8 });
        break;
    }
    default: b2_store(&m->b, below(m, 3) * 2, m->memory, below(m, 8 * WHOLES - 8), pick(m, B2_I32)); break;
    }
}

typedef struct Question { int type, cc; B2V a, b; } Question;

/// Two values and a condition. One in three reads its left side from memory right in front, which the back end puts into the comparison.
static Question make_question(Maker *m)
{
    Question q = { .type = below(m, 3) };
    q.cc = below(m, q.type == B2_F64 ? B2_ULT : B2_UGT + 1);
    q.a = pick_value(m, q.type);
    q.b = pick(m, q.type);
    if (q.type != B2_F64 && below(m, 3) == 0) {
        int width = q.type == B2_I64 ? B2_M64 : B2_M32;
        if (q.type == B2_I32 && below(m, 2)) {
            width = below(m, 2) ? B2_M8 : B2_M16;
            q.b = b2_constant(&m->b, below(m, 128));
            q.cc = below(m, 2) ? B2_EQ : B2_NE;
        }
        const B2V index = below(m, 2) ? make_index(m) : B2_NONE;
        q.a = index ? b2_load_at(&m->b, width, m->memory, index, 4, 4) : b2_load(&m->b, width, m->memory, below(m, 8 * WHOLES - 8));
        if (below(m, 4) == 0)
            keep(m, q.a, q.type, true);
    }
    return q;
}

static void make_call(Maker *m)
{
    const int which = below(m, FUNCTIONS);
    static const uint8_t types[] = { B2_I64, B2_I64, B2_F64, B2_I32 };
    B2V args[6];
    B2V function = below(m, 3) ? b2_constant(&m->b, (int64_t)data[which]) : b2_emit(&m->b, (B2Op){ .op = B2_LDD, .type = B2_I64, .d = 8 * which });
    for (int i = 0; i < function_args[which]; i++)
        args[i] = pick_known(m, below(m, 3), true).v;
    const B2V v = b2_call(&m->b, types[which], function, function_args[which], args, below(m, 2));
    if (which == GIVES_TWO && below(m, 4))
        keep(m, b2_one(&m->b, B2_RESULT2, B2_I64, 0), B2_I64, true);
    keep(m, v, types[which], which != GIVES_FRACTION);
}

static void make_operation(Maker *m)
{
    static const uint8_t wholes[] = { B2_ADD, B2_SUB, B2_MUL, B2_AND, B2_OR, B2_XOR }, shifts[] = { B2_SHL, B2_SHR, B2_SAR }, fractions[] = { B2_FADD, B2_FSUB, B2_FMUL, B2_FDIV };
    B2 *b = &m->b;
    const int type = below(m, 2) ? B2_I32 : B2_I64;
    switch (below(m, m->is_straight ? 16 : 19)) {
    case 0: case 1: case 2: keep(m, b2_two(b, wholes[below(m, countof(wholes))], type, pick(m, type), pick(m, type)), type, true); break;
    case 3: keep(m, b2_two(b, shifts[below(m, countof(shifts))], type, pick_value(m, type), pick(m, B2_I32)), type, true); break;
    case 4: case 5: keep(m, b2_two(b, fractions[below(m, countof(fractions))], B2_F64, pick(m, B2_F64), pick(m, B2_F64)), B2_F64, false); break;
    case 6: keep(m, b2_one(b, below(m, 3) ? B2_FNEG : B2_FSQRT, B2_F64, pick_value(m, B2_F64)), B2_F64, false); break;
    case 7:
        if (below(m, 2))
            keep(m, b2_one(b, below(m, 2) ? B2_I2F : B2_U2F, B2_F64, pick(m, B2_I32)), B2_F64, true);
        else
            keep(m, b2_one(b, B2_F2L, B2_I64, pick(m, B2_F64)), B2_I64, true);
        break;
    case 8: keep(m, b2_one(b, below(m, 2) ? B2_NEG : B2_NOT, type, pick(m, type)), type, true); break;
    case 9:
        if (below(m, 2))
            keep(m, b2_one(b, below(m, 2) ? B2_ZEXT : B2_SEXT, B2_I64, pick(m, B2_I32)), B2_I64, true);
        else
            keep(m, b2_one(b, B2_LOW, B2_I32, pick(m, B2_I64)), B2_I32, true);
        break;
    case 10: {
        const Known k = pick_known(m, B2_F64, true);
        keep(m, b2_one(b, B2_F2B, B2_I64, k.v), B2_I64, true);
        keep(m, b2_one(b, B2_B2F, B2_F64, pick(m, B2_I64)), B2_F64, true);
        break;
    }
    case 11: {
        static const int by[] = { 1, 3, 7, 10, -5, 4096, INT32_MIN };
        const int64_t divisor = by[below(m, countof(by))];
        keep(m, b2_two(b, below(m, 2) ? B2_DIV : B2_MOD, type, pick_value(m, type), b2_constant(b, type == B2_I32 ? (int64_t)(uint32_t)divisor : divisor)), type, true);
        break;
    }
    case 12: {
        const Question q = make_question(m);
        keep(m, b2_emit(b, (B2Op){ .op = B2_SETC, .type = q.type, .cc = q.cc, .a = q.a, .b = q.b }), B2_I32, true);
        break;
    }
    case 13: make_load(m); break;
    case 14: make_store(m); break;
    case 15: {
        const B2V index = below(m, 2) ? pick_value(m, B2_I64) : B2_NONE;
        if (below(m, 3))
            make_call(m);
        else
            keep(m, b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = pick_value(m, B2_I64), .b = b2_is_constant(index) ? B2_NONE : index, .scale = 1 << below(m, 4), .d = below(m, 2000) - 1000 }), B2_I64, true);
        break;
    }
    case 16: {
        const Question q = make_question(m);
        const uint32_t exit = make_exit(m);
        b->exits[exit].aux = below(m, 2);
        b2_guard(b, q.type, q.cc, q.a, q.b, exit);
        break;
    }
    case 17: {
        static const uint8_t careful[] = { B2_ADDO, B2_SUBO, B2_MULO };
        const B2V left = pick(m, B2_I32), right = pick(m, B2_I32);
        const uint32_t exit = make_exit(m);
        keep(m, b2_emit(b, (B2Op){ .op = careful[below(m, 3)], .type = B2_I32, .a = left, .b = right, .d = exit }), B2_I32, true);
        break;
    }
    default: {
        const B2V v = below(m, 2) ? b2_one(b, B2_I2F, B2_F64, pick(m, B2_I32)) : pick_value(m, B2_F64);
        const uint32_t exit = make_exit(m);
        keep(m, b2_emit(b, (B2Op){ .op = B2_F2I, .type = B2_I32, .a = v, .d = exit }), B2_I32, true);
        break;
    }
    }
}

static void make_statements(Maker *m, int count);

enum { MOST_PHIS = 6 };
/// The ways into a block: each ends with one B2_SET for each phi, whose number is only known when the block begins.
typedef struct Meeting { int count; uint8_t types[MOST_PHIS]; uint32_t sets[2][MOST_PHIS]; } Meeting;

static void make_sets(Maker *m, Meeting *at, int way)
{
    B2V values[MOST_PHIS];
    for (int i = 0; i < at->count; i++)
        values[i] = pick(m, at->types[i]);
    for (int i = 0; i < at->count; i++)
        at->sets[way][i] = b2_emit(&m->b, (B2Op){ .op = B2_SET, .b = values[i] });
}
static void make_phis(Maker *m, const Meeting *at, int ways, B2V *phis)
{
    for (int i = 0; i < at->count; i++) {
        phis[i] = b2_emit(&m->b, (B2Op){ .op = B2_PHI, .type = at->types[i] });
        for (int way = 0; way < ways; way++)
            m->b.ops[at->sets[way][i]].a = phis[i];
    }
    for (int i = 0; i < at->count; i++)
        keep(m, phis[i], at->types[i], false);
}
static Meeting new_meeting(Maker *m)
{
    Meeting at = { .count = below(m, MOST_PHIS + 1) };
    for (int i = 0; i < at.count; i++)
        at.types[i] = below(m, 3);
    return at;
}

static void make_branch(Maker *m)
{
    B2 *b = &m->b;
    const uint32_t yes = b2_new_block(b, below(m, 3) == 0), no = b2_new_block(b, below(m, 3) == 0), after = b2_new_block(b, false);
    const Question q = make_question(m);
    const int count = m->count, inside = 1 + below(m, 6);
    Meeting at = new_meeting(m);
    B2V phis[MOST_PHIS];
    if (below(m, 3) == 0) {
        b2_branch(b, q.type, q.cc, q.a, q.b, yes, after);
        b2_begin(b, yes);
        make_statements(m, inside);
        if (below(m, 3))
            b2_jump(b, after);
        else if (below(m, 2))
            b2_finish(b, (B2Op){ .op = B2_RET, .a = pick(m, B2_I64), .b = pick(m, B2_I32) });
        else {
            const uint32_t exit = make_exit(m);
            b2_finish(b, (B2Op){ .op = B2_EXIT, .d = exit });
        }
        m->count = count;
        b2_begin(b, after);
        return;
    }
    b2_branch(b, q.type, q.cc, q.a, q.b, yes, no);
    b2_begin(b, yes);
    make_statements(m, inside);
    make_sets(m, &at, 0);
    b2_jump(b, after);
    m->count = count;
    b2_begin(b, no);
    make_statements(m, below(m, 6));
    make_sets(m, &at, 1);
    b2_jump(b, after);
    m->count = count;
    b2_begin(b, after);
    make_phis(m, &at, 2, phis);
}

/// A loop goes round up to six times. Its counter is a phi, or lies in memory.
static void make_loop(Maker *m)
{
    B2 *b = &m->b;
    const uint32_t header = b2_new_block(b, false), latch = b2_new_block(b, below(m, 4) == 0), after = b2_new_block(b, below(m, 4) == 0);
    const bool in_memory = below(m, 3) == 0;
    const int32_t counter_at = 8 * (WHOLES + FRACTIONS + m->depth);
    const B2V times = b2_constant(b, 1 + below(m, 6));
    Meeting at = new_meeting(m);
    B2V phis[MOST_PHIS], counter = B2_NONE;
    uint32_t start = 0;
    if (in_memory)
        b2_store(b, B2_M32, m->memory, counter_at, times);
    make_sets(m, &at, 0);
    if (!in_memory)
        start = b2_emit(b, (B2Op){ .op = B2_SET, .b = times });
    b2_jump(b, header);
    b2_begin(b, header);
    if (!in_memory) {
        counter = b2_emit(b, (B2Op){ .op = B2_PHI, .type = B2_I32 });
        b->ops[start].a = counter;
    }
    make_phis(m, &at, 1, phis);
    make_statements(m, 1 + below(m, 8));
    B2V less = B2_NONE;
    if (in_memory) {
        b2_finish(b, (B2Op){ .op = B2_BRDEC, .type = B2_I32, .a = m->memory, .b = counter_at, .c = after, .d = latch });
    } else {
        less = b2_two(b, B2_SUB, B2_I32, counter, b2_constant(b, 1));
        b2_branch(b, B2_I32, B2_NE, less, b2_constant(b, 0), latch, after);
    }
    b2_begin(b, latch);
    make_sets(m, &at, 1);
    for (int i = 0; i < at.count; i++)
        b->ops[at.sets[1][i]].a = phis[i];
    if (!in_memory)
        b2_emit(b, (B2Op){ .op = B2_SET, .a = counter, .b = less });
    b2_jump(b, header);
    b2_begin(b, after);
}

static void make_statements(Maker *m, int count)
{
    m->depth++;
    for (; count > 0 && m->left > 0; count--, m->left--) {
        const int what = m->is_straight || m->depth > 4 ? 9 : below(m, 10);
        if (what == 0)
            make_loop(m);
        else if (what == 1)
            make_branch(m);
        else
            make_operation(m);
    }
    m->depth--;
}

static void make_program(Maker *m, uint64_t number, bool is_straight)
{
    B2 *b = &m->b;
    m->state = number;
    m->is_straight = is_straight;
    m->count = m->depth = 0;
    m->left = 200;
    b2_reset(b);
    b->frame_bytes = 8 * FRAME_SLOTS + (number % 7 ? 0 : LARGE_FRAME);
    b2_begin(b, b2_new_block(b, false));
    m->memory = b2_emit(b, (B2Op){ .op = B2_PARAM, .type = B2_I64, .d = 0 });
    for (int i = 1; i < 6; i++)
        keep(m, b2_emit(b, (B2Op){ .op = B2_PARAM, .type = B2_I64, .d = i }), B2_I64, true);
    for (int i = 0; i < FRAME_SLOTS; i++)
        b2_store(b, B2_M64, B2_FRAME, -B2_KEPT_BYTES - 8 * (1 + i), b2_constant(b, i * 77));
    keep(m, b2_emit(b, (B2Op){ .op = B2_LDD, .type = B2_I64, .d = 8 * (FUNCTIONS + below(m, DATA - FUNCTIONS)) }), B2_I64, true);
    make_statements(m, 6 + below(m, 50));
    for (int i = 0; i < m->count; i++)
        if (below(m, 3) == 0)
            b2_store(b, m->known[i].type == B2_F64 ? B2_MF64 : m->known[i].type == B2_I64 ? B2_M64 : B2_M32, m->memory, 8 * (m->known[i].type == B2_F64 ? WHOLES + below(m, FRACTIONS) : below(m, WHOLES)), m->known[i].v);
    const B2V first = pick(m, B2_I64), second = pick(m, B2_I32);
    b2_finish(b, (B2Op){ .op = B2_RET, .a = first, .b = second });
}

/// What the operations mean, written down once more without a thought of registers.
typedef struct Machine {
    const B2 *b;
    uint64_t *values;
    uint64_t frame[FRAME_SLOTS];
    Outcome *out;
} Machine;

static uint64_t value_of(const Machine *x, B2V v)
{
    if (b2_is_constant(v))
        return b2_value_of(x->b, v);
    return v == B2_FRAME ? (uintptr_t)(x->frame + FRAME_SLOTS) + B2_KEPT_BYTES : v == B2_NONE ? 0 : x->values[v];
}

static bool holds(int type, int cc, uint64_t a, uint64_t b)
{
    if (type == B2_F64) {
        const double x = number_of(a), y = number_of(b);
        switch (cc) {
        case B2_EQ: return x == y;
        case B2_NE: return x != y;
        case B2_LT: return x < y;
        case B2_GE: return x >= y;
        case B2_LE: return x <= y;
        default: return x > y;
        }
    }
    const int64_t x = type == B2_I32 ? (int32_t)a : (int64_t)a, y = type == B2_I32 ? (int32_t)b : (int64_t)b;
    if (type == B2_I32)
        a = (uint32_t)a, b = (uint32_t)b;
    switch (cc) {
    case B2_EQ: return x == y;
    case B2_NE: return x != y;
    case B2_LT: return x < y;
    case B2_GE: return x >= y;
    case B2_LE: return x <= y;
    case B2_GT: return x > y;
    case B2_ULT: return a < b;
    case B2_UGE: return a >= b;
    case B2_ULE: return a <= b;
    default: return a > b;
    }
}

static void log_value(Outcome *out, uint64_t v)
{
    if (out->logged < countof(out->log))
        out->log[out->logged++] = v;
    else
        out->is_too_long = true;
}
/// One for all NaN, and only the half that counts of a small number.
static uint64_t plain(int type, uint64_t v) { return type == B2_I32 ? (uint32_t)v : type == B2_F64 && isnan(number_of(v)) ? 0x7ff8000000000000 : v; }

/// What an exit gives back that ends the program: both halves of the result have to come through.
static B2Pair ends_at(uint32_t number) { return (B2Pair){ 0x1234567800000000 | number, ~(uint64_t)number }; }

static void leave(Machine *x, uint32_t number)
{
    const B2Exit *exit = &x->b->exits[number];
    log_value(x->out, number);
    if (!exit->aux) {
        x->out->first = ends_at(number).first;
        x->out->second = ends_at(number).second;
    }
    for (uint32_t i = 0; i < exit->count; i++) {
        const B2Line *line = &x->b->lines[exit->first + i];
        log_value(x->out, plain(line->kind, value_of(x, line->v)));
    }
}

static uint64_t load_from(int width, uint64_t at)
{
    const void *p = (const void *)(uintptr_t)at;
    uint64_t v = 0;
    memcpy(&v, p, width <= B2_M8S ? 1 : width <= B2_M16S ? 2 : width <= B2_M32S || width == B2_MF32 ? 4 : 8);
    switch (width) {
    case B2_M8S: return (uint32_t)(int32_t)(int8_t)v;
    case B2_M16S: return (uint32_t)(int32_t)(int16_t)v;
    case B2_M32S: return (uint64_t)(int64_t)(int32_t)v;
    case B2_MF32: { float f; memcpy(&f, &v, 4); return bits_of(f); }
    default: return v;
    }
}

static void interpret(const B2 *b, const uint64_t *args, Outcome *out)
{
    Machine machine = { .b = b, .values = calloc(b->op_count + 1, sizeof(uint64_t)), .out = out }, *x = &machine;
    uint64_t *values = x->values, second = 0;
    for (uint32_t i = b->blocks[0].first;;) {
        const B2Op *op = &b->ops[i];
        const uint64_t l = op->op == B2_SET || op->op == B2_PHI ? 0 : value_of(x, op->a), r = op->op == B2_CALL || op->op == B2_BRDEC || op->op == B2_SET ? 0 : value_of(x, op->b);
        const uint64_t at = l + r * op->scale + (int64_t)op->d;
        const bool is_small = op->type == B2_I32;
        uint64_t v = 0;
        int64_t whole;
        uint32_t to = 0;
        switch (op->op) {
        case B2_NOP: case B2_PHI: i++; continue;
        case B2_PARAM: v = args[op->d]; break;
        case B2_SET: {
            uint64_t ready[64];
            uint32_t end = i;
            for (; b->ops[end].op == B2_SET; end++)
                ready[end - i] = value_of(x, b->ops[end].b);
            for (uint32_t k = i; k < end; k++)
                values[b->ops[k].a] = ready[k - i];
            i = end;
            continue;
        }
        case B2_ADD: v = l + r; break;
        case B2_SUB: v = l - r; break;
        case B2_MUL: v = l * r; break;
        case B2_AND: v = l & r; break;
        case B2_OR: v = l | r; break;
        case B2_XOR: v = l ^ r; break;
        case B2_SHL: v = l << (r & (is_small ? 31 : 63)); break;
        case B2_SHR: v = is_small ? (uint32_t)l >> (r & 31) : l >> (r & 63); break;
        case B2_SAR: v = is_small ? (uint64_t)((int32_t)l >> (r & 31)) : (uint64_t)((int64_t)l >> (r & 63)); break;
        case B2_NEG: v = 0 - l; break;
        case B2_NOT: v = ~l; break;
        case B2_ADDO: case B2_SUBO: case B2_MULO:
            whole = op->op == B2_ADDO ? (int64_t)(int32_t)l + (int32_t)r : op->op == B2_SUBO ? (int64_t)(int32_t)l - (int32_t)r : (int64_t)(int32_t)l * (int32_t)r;
            if (whole != (int32_t)whole) {
                leave(x, op->d);
                goto done;
            }
            v = whole;
            break;
        case B2_DIV: v = is_small ? (uint64_t)((int32_t)l / (int32_t)r) : (uint64_t)((int64_t)l / (int64_t)r); break;
        case B2_MOD: v = is_small ? (uint64_t)((int32_t)l % (int32_t)r) : (uint64_t)((int64_t)l % (int64_t)r); break;
        case B2_FADD: v = bits_of(number_of(l) + number_of(r)); break;
        case B2_FSUB: v = bits_of(number_of(l) - number_of(r)); break;
        case B2_FMUL: v = bits_of(number_of(l) * number_of(r)); break;
        case B2_FDIV: v = bits_of(number_of(l) / number_of(r)); break;
        case B2_FNEG: v = l ^ 1ull << 63; break;
        case B2_FSQRT: v = bits_of(sqrt(number_of(l))); break;
        case B2_I2F: v = bits_of((int32_t)l); break;
        case B2_U2F: v = bits_of((uint32_t)l); break;
        case B2_F2L: {
            const double d = number_of(l);
            v = d != d ? OF_A_NAN : d >= -0x1p63 && d < 0x1p63 ? (uint64_t)(int64_t)d : (uint64_t)INT64_MIN;
            break;
        }
        case B2_F2I: {
            const double d = number_of(l);
            if (!(d >= INT32_MIN && d <= INT32_MAX) || bits_of((int32_t)d) != l) {
                leave(x, op->d);
                goto done;
            }
            v = (uint32_t)(int32_t)d;
            break;
        }
        case B2_F2B: case B2_B2F: v = l; break;
        case B2_ZEXT: case B2_LOW: v = (uint32_t)l; break;
        case B2_SEXT: v = (uint64_t)(int64_t)(int32_t)l; break;
        case B2_LD: v = load_from(op->cc, at); break;
        case B2_ST: {
            const uint64_t c = value_of(x, op->c);
            memcpy((void *)(uintptr_t)at, &c, op->cc <= B2_M8S ? 1 : op->cc <= B2_M16S ? 2 : op->cc <= B2_M32S ? 4 : 8);
            i++;
            continue;
        }
        case B2_LDD: v = data[op->d / 8]; break;
        case B2_LEA: v = at; break;
        case B2_ADDM: {
            uint32_t number;
            memcpy(&number, (void *)(uintptr_t)(l + op->d), 4);
            number += (uint32_t)b2_value_of(b, op->c);
            memcpy((void *)(uintptr_t)(l + op->d), &number, 4);
            i++;
            continue;
        }
        case B2_SETC: values[i++] = holds(op->type, op->cc, l, r); continue;
        case B2_CALL: {
            uint64_t a[6] = { 0 };
            for (uint32_t k = 0; k < op->c; k++) {
                const B2V arg = b->args[op->b + k];
                a[k] = value_of(x, arg);
            }
            if (l == data[MIXES])
                v = mixes(a[0], a[1], a[2], a[3], a[4], a[5]);
            else if (l == data[GIVES_TWO]) {
                const B2Pair two = gives_two(a[0], a[1]);
                v = two.first;
                second = two.second;
            } else
                v = l == data[GIVES_FRACTION] ? bits_of(gives_fraction(a[0], a[1])) : gives_half(a[0]);
            break;
        }
        case B2_RESULT2: v = second; break;
        case B2_GUARD:
            i++;
            if (holds(op->type, op->cc, l, r))
                continue;
            leave(x, op->d);
            if (!b->exits[op->d].aux)
                goto done;
            continue;
        case B2_JMP: to = op->d; break;
        case B2_BR: to = holds(op->type, op->cc, l, r) ? op->c : (uint32_t)op->d; break;
        case B2_BRDEC: {
            int32_t number;
            memcpy(&number, (void *)(uintptr_t)(l + op->b), 4);
            whole = (int64_t)number - 1;
            number = whole;
            memcpy((void *)(uintptr_t)(l + op->b), &number, 4);
            to = whole <= 0 ? op->c : (uint32_t)op->d;
            break;
        }
        case B2_RET:
            out->has_returned = true;
            out->first = l;
            out->second = r;
            goto done;
        case B2_EXIT: leave(x, op->d); goto done;
        default: abort();
        }
        if (op->op >= B2_ENDS) {
            i = b->blocks[to].first;
            continue;
        }
        values[i++] = is_small ? (uint32_t)v : v;
    }
done:
    free(values);
}

/// The compiled program that runs now.
static struct { const B2 *b; Outcome *out; uintptr_t code; } running;

/// An exit of the machine code: reads the values of its lines from where they are, and ends the program or goes on behind the guard.
B2_CALLED B2Pair b2_take_exit(uint64_t *registers, void *owner, uint32_t number, char *frame)
{
    const B2 *b = running.b;
    const B2Exit *exit = &b->exits[number];
    CHECK(owner == &running);
    log_value(running.out, number);
    for (uint32_t i = 0; i < exit->count; i++) {
        const B2Line *line = &b->lines[exit->first + i];
        const int place = b2_is_constant(line->v) ? B2_NOWHERE : b->place[line->v];
        CHECK(b2_is_constant(line->v) || place >= 0);
        log_value(running.out, plain(line->kind, b2_is_constant(line->v) ? (uint64_t)b2_value_of(b, line->v) : place < 0 ? 0 : place < B2_SPILL ? registers[place] : *(uint64_t *)(frame + b2_spill_at(b, place))));
    }
    if (exit->aux)
        registers[B2_GOES_ON] = running.code + exit->behind;
    return exit->aux ? (B2Pair){ 0 } : ends_at(number);
}

/// Calls the code with six arguments and marks in the registers that belong to the caller. `out` gets both results and these registers.
#ifdef __aarch64__
enum { KEPT = 18 };
__attribute__((naked, noinline)) static void enter(uintptr_t code, const uint64_t *args, uint64_t *out)
{
    __asm__("stp x29, x30, [sp, #-176]!\n mov x29, sp\n stp x19, x20, [sp, #16]\n stp x21, x22, [sp, #32]\n stp x23, x24, [sp, #48]\n stp x25, x26, [sp, #64]\n stp x27, x28, [sp, #80]\n"
            "stp d8, d9, [sp, #96]\n stp d10, d11, [sp, #112]\n stp d12, d13, [sp, #128]\n stp d14, d15, [sp, #144]\n str x2, [sp, #160]\n"
            "mov x9, x0\n mov x10, x1\n"
            "mov x19, #101\n mov x20, #102\n mov x21, #103\n mov x22, #104\n mov x23, #105\n mov x24, #106\n mov x25, #107\n mov x26, #108\n mov x27, #109\n mov x28, #110\n"
            "mov x11, #111\n fmov d8, x11\n mov x11, #112\n fmov d9, x11\n mov x11, #113\n fmov d10, x11\n mov x11, #114\n fmov d11, x11\n"
            "mov x11, #115\n fmov d12, x11\n mov x11, #116\n fmov d13, x11\n mov x11, #117\n fmov d14, x11\n mov x11, #118\n fmov d15, x11\n"
            "ldp x0, x1, [x10]\n ldp x2, x3, [x10, #16]\n ldp x4, x5, [x10, #32]\n blr x9\n ldr x9, [sp, #160]\n stp x0, x1, [x9]\n"
            "stp x19, x20, [x9, #16]\n stp x21, x22, [x9, #32]\n stp x23, x24, [x9, #48]\n stp x25, x26, [x9, #64]\n stp x27, x28, [x9, #80]\n"
            "stp d8, d9, [x9, #96]\n stp d10, d11, [x9, #112]\n stp d12, d13, [x9, #128]\n stp d14, d15, [x9, #144]\n"
            "ldp x19, x20, [sp, #16]\n ldp x21, x22, [sp, #32]\n ldp x23, x24, [sp, #48]\n ldp x25, x26, [sp, #64]\n ldp x27, x28, [sp, #80]\n"
            "ldp d8, d9, [sp, #96]\n ldp d10, d11, [sp, #112]\n ldp d12, d13, [sp, #128]\n ldp d14, d15, [sp, #144]\n ldp x29, x30, [sp], #176\n ret\n");
}
#else
enum { KEPT = 5 };
__attribute__((naked, noinline)) static void enter(uintptr_t code, const uint64_t *args, uint64_t *out)
{
    __asm__("pushq %rbp\n movq %rsp, %rbp\n pushq %rbx\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n pushq %rdx\n"
            "movq %rdi, %rax\n movq %rsi, %r10\n"
            "movq $101, %rbx\n movq $102, %r12\n movq $103, %r13\n movq $104, %r14\n movq $105, %r15\n"
            "movq 0(%r10), %rdi\n movq 8(%r10), %rsi\n movq 16(%r10), %rdx\n movq 24(%r10), %rcx\n movq 32(%r10), %r8\n movq 40(%r10), %r9\n"
            "callq *%rax\n popq %rcx\n movq %rax, 0(%rcx)\n movq %rdx, 8(%rcx)\n"
            "movq %rbx, 16(%rcx)\n movq %r12, 24(%rcx)\n movq %r13, 32(%rcx)\n movq %r14, 40(%rcx)\n movq %r15, 48(%rcx)\n"
            "popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbx\n popq %rbp\n retq\n");
}
#endif

enum { CODE_ROOM = 1 << 20 };
static uint8_t *code_room;

static bool put_down(B2 *b)
{
    b->owner = NULL;
    if (!b2_compile(b))
        return false;
    CHECK(!b->is_wrong);
    const uint32_t most = b->code_count;
    b->owner = &running;
    const bool is_written = most + sizeof(data) < CODE_ROOM && b2_write_for(b, (uintptr_t)code_room, (uintptr_t)code_room + CODE_ROOM - sizeof(data)) && b->code_count <= most;
    CHECK(is_written);
    if (!is_written)
        return false;
    if (mprotect(code_room, CODE_ROOM, PROT_READ | PROT_WRITE))
        abort();
    memcpy(code_room, b->code, b->code_count);
    __builtin___clear_cache((char *)code_room, (char *)code_room + b->code_count);
    memcpy(code_room + CODE_ROOM - sizeof(data), data, sizeof(data));
    if (mprotect(code_room, CODE_ROOM, PROT_READ | PROT_EXEC))
        abort();
    return true;
}

static void run_code(const B2 *b, const uint64_t *args, Outcome *out)
{
    uint64_t left[2 + KEPT];
    running.b = b;
    running.out = out;
    running.code = (uintptr_t)code_room;
    enter(running.code, args, left);
    for (int i = 0; i < KEPT; i++)
        CHECK(left[2 + i] == (uint64_t)(101 + i));
    out->first = left[0];
    out->second = left[1];
}

static void fill(Maker *m, Outcome *out, uint64_t *args)
{
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < SLOTS; i++)
        out->memory[i] = i < WHOLES ? (below(m, 2) ? next_random(m) : (uint64_t)(int64_t)(below(m, 300) - 150)) : bits_of(below(m, 2000) / 8.0 - 100);
    args[0] = (uintptr_t)out->memory;
    for (int i = 1; i < 6; i++)
        args[i] = below(m, 2) ? next_random(m) : (uint64_t)(int64_t)(below(m, 300) - 150);
}

static int returns, exits_seen, behinds;

#include "back/graphs.h"

static int graphs, with_spills, refused;

/// Runs one program both ways. A graph may have more loops inside of each other than the back end takes: that one is refused, and nothing runs.
static void one_program(Maker *m, uint64_t number, bool is_graph)
{
    static Outcome wanted[INPUTS], seen;
    uint64_t args[INPUTS][6], state[INPUTS];
    program = number;
#ifdef B2_NEAR_BYTES
    longest_near = number % 5 ? UINT32_MAX : 0;
#endif
    if (is_graph)
        make_graph(m, number);
    else
        make_program(m, number, false);
    if (m->b.failed) {
        CHECK(!"a program that was not made");
        return;
    }
    for (int i = 0; i < INPUTS; i++) {
        state[i] = m->state;
        fill(m, &wanted[i], args[i]);
        interpret(&m->b, args[i], &wanted[i]);
    }
    if (!put_down(&m->b)) {
        CHECK(is_graph);
        refused++;
        m->b.failed = false;
        return;
    }
    graphs += is_graph;
    with_spills += is_graph && m->b.spills;
    for (int i = 0; i < INPUTS; i++) {
        const Outcome *w = &wanted[i];
        m->state = state[i];
        fill(m, &seen, args[i]);
        run_code(&m->b, args[i], &seen);
        returns += w->has_returned;
        exits_seen += !w->has_returned;
        behinds += w->has_returned && w->logged;
        const uint64_t low = w->has_returned ? UINT32_MAX : UINT64_MAX;
        bool is_same = w->first == seen.first && (w->second & low) == (seen.second & low);
        CHECK(is_same);
        CHECK(w->is_too_long == seen.is_too_long && w->logged == seen.logged && !memcmp(w->log, seen.log, w->logged * sizeof(uint64_t)));
        for (int k = 0; k < SLOTS; k++)
            is_same &= k >= WHOLES && k < WHOLES + FRACTIONS ? plain(B2_F64, w->memory[k]) == plain(B2_F64, seen.memory[k]) : w->memory[k] == seen.memory[k];
        CHECK(is_same);
    }
}

/// Programs without branches, in which a value gets the place of another one that is still needed. The verifier has to see each of them.
static void the_verifier_sees_a_lost_value(Maker *m)
{
    int planted = 0;
    fflush(stderr);
    const int err = dup(STDERR_FILENO), nowhere = open("/dev/null", O_WRONLY);
    dup2(nowhere, STDERR_FILENO);
    for (uint64_t number = 0; number < 400; number++) {
        program = number;
        make_program(m, number, true);
        B2 *b = &m->b;
        if (!b2_allocate(b))
            continue;
        b2_verify(b);
        CHECK(!b->is_wrong);
        for (int tries = 0; tries < 50; tries++) {
            const uint32_t v = 2 + below(m, b->op_count - 2), w = v + 1 + below(m, 30);
            if (w >= b->op_count || !b2_gives(b->ops[v].op) || !b2_gives(b->ops[w].op) || b->place[v] < 0 || b->place[w] < 0 || b->end[v] <= 2 * w + 1 || b2_class(&b->ops[v]) != b2_class(&b->ops[w]))
                continue;
            const int16_t place = b->place[w];
            b->place[w] = b->place[v];
            b2_verify(b);
            CHECK(b->is_wrong);
            b->place[w] = place;
            planted++;
            break;
        }
    }
    fflush(stderr);
    dup2(err, STDERR_FILENO);
    close(err);
    close(nowhere);
    CHECK(planted > 200);
    printf("ok   the verifier sees a value that was lost, %d times\n", planted);
}

/// -1 as 64 bits where a value of 32 bits is wanted: once in front of the operation that makes 64 of them, once on the way into a phi.
static void the_verifier_sees_a_wide_constant(Maker *m)
{
    fflush(stderr);
    const int err = dup(STDERR_FILENO), nowhere = open("/dev/null", O_WRONLY);
    dup2(nowhere, STDERR_FILENO);
    program = 0;
    for (int i = 0; i < 4; i++) {
        B2 *b = &m->b;
        const B2V one = (b2_reset(b), b2_constant(b, i & 1 ? -1 : (int64_t)UINT32_MAX));
        b->frame_bytes = 64;
        b2_begin(b, b2_new_block(b, false));
        B2V v = one;
        if (i & 2) {
            const uint32_t next = b2_new_block(b, false), set = b2_emit(b, (B2Op){ .op = B2_SET, .b = one });
            b2_jump(b, next);
            b2_begin(b, next);
            v = b2_emit(b, (B2Op){ .op = B2_PHI, .type = B2_I32 });
            b->ops[set].a = v;
        } else {
            v = b2_one(b, B2_ZEXT, B2_I64, one);
        }
        b2_finish(b, (B2Op){ .op = B2_RET, .a = v, .b = v });
        const bool is_there = b2_allocate(b);
        CHECK(is_there);
        if (is_there)
            b2_verify(b);
        CHECK(b->is_wrong == (i & 1));
    }
    fflush(stderr);
    dup2(err, STDERR_FILENO);
    close(err);
    close(nowhere);
    puts("ok   the verifier sees a constant with something above 32 bits");
}

/// The lowest address that the code uses by itself lies above everything that a function uses which it calls.
static uintptr_t called_at;
static B2_CALLED no_inline uint64_t says_where(uint64_t bottom)
{
    called_at = (uintptr_t)__builtin_frame_address(0);
    return bottom;
}
static void the_bottom_is_the_bottom(Maker *m)
{
    B2 *b = &m->b;
    program = 0;
    b2_reset(b);
    b->frame_bytes = 64;
    b2_begin(b, b2_new_block(b, false));
    const B2V bottom = b2_emit(b, (B2Op){ .op = B2_BOTTOM, .type = B2_I64, .d = 0 }), lower = b2_emit(b, (B2Op){ .op = B2_BOTTOM, .type = B2_I64, .d = 4096 });
    const B2V back = b2_call(b, B2_I64, b2_constant(b, (int64_t)(uintptr_t)says_where), 1, &bottom, false);
    b2_finish(b, (B2Op){ .op = B2_RET, .a = back, .b = lower });
    static Outcome out;
    const uint64_t args[6] = { 0 };
    const bool is_down = put_down(b);
    CHECK(is_down);
    if (!is_down)
        return;
    run_code(b, args, &out);
    CHECK(out.first > called_at && out.first - out.second == 4096);
#ifndef B2_SIMULATES
    CHECK(out.first - called_at < 256);
#endif
    puts("ok   the bottom is the bottom");
}

/// One address in every form that a writer may have for it: with an index and without, close, far, and at the edges of what an instruction holds. A program reads or writes
/// there, adds to the 32 bits there, and gives the address.
static void every_address_is_found(Maker *m)
{
    static const int32_t distances[] = { 0, 8, 248, 255, 256, 257, 32760, 32761, 32768, 40000, 65535, 262144, -1, -256, -257, -4096, -40000 };
    static const int32_t added[] = { 1, -1, 4095, 4096, 4097, -4097, 0xfff000, 0x1000000, 0x12345678, INT32_MIN };
    static uint8_t room[1 << 20];
    enum { MIDDLE = 500000, INDEX = 1003 };
    B2 *b = &m->b;
    int count = 0;
    for (int i = 0; i < countof(room); i++)
        room[i] = i * 131 >> 3;
    for (int width = 0; width < B2_MF32; width++) {
        for (int k = 0; k < countof(distances) * 16; k++) {
            const int32_t distance = distances[k / 16], more = added[count % countof(added)];
            const int scale = 1 << (k & 3), type = width == B2_MF64 ? B2_F64 : width == B2_M64 || width == B2_M32S ? B2_I64 : B2_I32;
            const bool has_index = k & 4, stores = k & 8;
            const int bytes = width <= B2_M8S ? 1 : width <= B2_M16S ? 2 : width <= B2_M32S ? 4 : 8;
            const uint64_t args[6] = { (uintptr_t)room + MIDDLE, INDEX, 0x1122334455667788 };
            uint8_t *at = room + MIDDLE + (has_index ? INDEX * scale : 0) + distance, wanted[8];
            static Outcome out;
            uint32_t number;
            B2V params[3];
            program = count++;
            b2_reset(b);
            b->frame_bytes = 64;
            b2_begin(b, b2_new_block(b, false));
            for (int i = 0; i < countof(params); i++)
                params[i] = b2_emit(b, (B2Op){ .op = B2_PARAM, .type = B2_I64, .d = i });
            const B2V index = has_index ? params[1] : B2_NONE;
            B2V v = params[2];
            memcpy(wanted, at, sizeof(wanted));
            if (stores) {
                const B2V given = type == B2_F64 ? b2_one(b, B2_B2F, B2_F64, v) : type == B2_I32 ? b2_one(b, B2_LOW, B2_I32, v) : v;
                b2_emit(b, (B2Op){ .op = B2_ST, .cc = width, .a = params[0], .b = index, .c = given, .scale = scale, .d = distance });
                memcpy(wanted, &args[2], bytes);
            } else {
                v = b2_load(b, width, params[0], distance);
                b->ops[v].b = index;
                b->ops[v].scale = scale;
                v = type == B2_F64 ? b2_one(b, B2_F2B, B2_I64, v) : type == B2_I32 ? b2_one(b, B2_ZEXT, B2_I64, v) : v;
            }
            const uint64_t first = stores ? args[2] : load_from(width, (uintptr_t)at);
            const B2V address = b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = params[0], .b = index, .scale = scale, .d = distance });
            b2_emit(b, (B2Op){ .op = B2_ADDM, .a = has_index ? address : params[0], .c = b2_constant(b, (uint32_t)more), .d = has_index ? 0 : distance });
            memcpy(&number, wanted, 4);
            number += (uint32_t)more;
            memcpy(wanted, &number, 4);
            b2_finish(b, (B2Op){ .op = B2_RET, .a = v, .b = address });
            const bool is_down = put_down(b);
            CHECK(is_down);
            if (!is_down)
                return;
            run_code(b, args, &out);
            CHECK(out.first == first && out.second == (uintptr_t)at && !memcmp(at, wanted, sizeof(wanted)));
        }
    }
    printf("ok   every address is found, %d of them\n", count);
}

int main(int argc, char **argv)
{
    static Maker maker = { .b = { .grow = grow } };
    const uint64_t first = argc > 1 ? strtoull(argv[1], NULL, 10) : 1, count = argc > 2 ? strtoull(argv[2], NULL, 10) : 6000;
    data[MIXES] = (uintptr_t)mixes;
    data[GIVES_TWO] = (uintptr_t)gives_two;
    data[GIVES_FRACTION] = (uintptr_t)gives_fraction;
    data[GIVES_HALF] = (uintptr_t)gives_half;
    for (int i = FUNCTIONS; i < DATA; i++)
        data[i] = 0x9e3779b97f4a7c15u * i;
    code_room = mmap(NULL, CODE_ROOM, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (code_room == MAP_FAILED)
        abort();
    the_verifier_sees_a_lost_value(&maker);
    the_verifier_sees_a_wide_constant(&maker);
    the_bottom_is_the_bottom(&maker);
    every_address_is_found(&maker);
    uint64_t done = 0;
    for (; done < count && failures < 5; done++)
        one_program(&maker, first + done, false);
    uint64_t drawn = 0;
    for (; drawn < count / 3 && failures < 5; drawn++)
        one_program(&maker, first + drawn, true);
    CHECK(argc > 2 || (graphs > 1900 && with_spills > 1000));
    CHECK(argc > 2 || (returns > 2000 && exits_seen > 2000 && behinds > 500));
    printf("ok   %llu programs, %d runs came back, %d of them behind an exit, %d ended at one\n", (unsigned long long)done, returns, behinds, exits_seen);
    printf("ok   %d graphs, %d of them with too few registers, %d refused\n", graphs, with_spills, refused);
    b2_free(&maker.b);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
#else
B2_CALLED B2Pair b2_take_exit(uint64_t *registers, void *owner, uint32_t number, char *frame) { return (B2Pair){ 0 }; }
int main(void)
{
    puts("0 checks, 0 failures: no writer for this processor");
    return 0;
}
#endif
