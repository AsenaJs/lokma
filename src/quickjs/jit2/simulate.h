/// For tests: runs the code that arm64.h writes on a processor of another kind, so that the whole engine can be tried with it where no arm64 is at hand.
/// `-DB2_SIMULATES` on x64 takes arm64.h as the writer. Each piece of code then begins with a jump into b2_simulate_entry(), and the code behind it is
/// followed here, one instruction after the other, on the stack of the thread. C is called with the convention of this processor.
///
/// Only what the writer writes is known, and nothing else goes on. An instruction is taken apart by the numbers in the manual of the processor.
/// `B2_WORDS` names a file that gets each different instruction once with how it was understood: `llvm-mc --triple=aarch64 --show-encoding` has to make the
/// same bits out of these words. After each call all registers that a function may change are changed. At the end those that it may not change have to be as
/// before. The assembly of b2_exit_thunk(), the memory for code and the calls themselves are not tried here, only on arm64.
#if !defined(__x86_64__) || !defined(__linux__)
#error "the simulator runs on Linux on x64"
#endif

typedef struct B2Machine {
    uint64_t x[32];
    uint64_t d[32];
    uint64_t sp;
    const uint8_t *pc;
    /// Where the last jumps stood, for whoever is lost.
    const uint8_t *jumps[8];
    uint32_t jump_count;
    bool n, z, c, v;
} B2Machine;

enum { B2_ENTRY_BYTES = 32 };
_Static_assert(sizeof(void *) == 8, "addresses of 64 bits");

static FILE *b2_words;
static uint32_t b2_seen[1 << 16];

static void b2_tell_all(uint32_t word, const char *format, ...)
{
    va_list args;
    if (b2_seen[(word * 0x9e3779b1u) >> 16] == word)
        return;
    b2_seen[(word * 0x9e3779b1u) >> 16] = word;
    char text[128];
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    fprintf(b2_words, "%08x\t%s\n", word, text);
}

#define b2_tell(...) do { if (unlikely(b2_words != NULL)) b2_tell_all(__VA_ARGS__); } while (0)
#define b2_name(...) do { if (unlikely(b2_words != NULL)) snprintf(__VA_ARGS__); } while (0)

static __attribute__((noreturn)) void b2_is_lost(const B2Machine *m, const char *what, uint32_t word)
{
    fflush(stdout);
    fprintf(stderr, "simulate: %s, instruction %08x at %p, sp %llx\n", what, word, (const void *)m->pc, (unsigned long long)m->sp);
    for (uint32_t i = m->jump_count > 8 ? m->jump_count - 8 : 0; i < m->jump_count; i++)
        fprintf(stderr, "simulate: a jump at %p, %08x\n", (const void *)m->jumps[i % 8], get_u32(m->jumps[i % 8]));
    abort();
}

static bool b2_is_true(const B2Machine *m, int cc)
{
    bool is_true;
    switch (cc >> 1) {
    case 0: is_true = m->z; break;
    case 1: is_true = m->c; break;
    case 2: is_true = m->n; break;
    case 3: is_true = m->v; break;
    case 4: is_true = m->c && !m->z; break;
    case 5: is_true = m->n == m->v; break;
    case 6: is_true = m->n == m->v && !m->z; break;
    default: return true;
    }
    return is_true != (cc & 1);
}

static uint64_t b2_sum(B2Machine *m, uint64_t left, uint64_t right, bool subtracts, bool wide, bool flags)
{
    if (!wide)
        left = (uint32_t)left, right = (uint32_t)right;
    if (subtracts)
        right = wide ? ~right : (uint32_t)~right;
    const unsigned __int128 whole = (unsigned __int128)left + right + subtracts;
    const uint64_t result = wide ? (uint64_t)whole : (uint32_t)whole;
    if (flags) {
        const int top = wide ? 63 : 31;
        m->n = result >> top & 1;
        m->z = result == 0;
        m->c = whole >> (top + 1) & 1;
        m->v = (~(left ^ right) & (left ^ result)) >> top & 1;
    }
    return result;
}

static uint64_t b2_pattern(uint32_t word, bool wide)
{
    const uint32_t n = word >> 22 & 1, turned = word >> 16 & 63, s = word >> 10 & 63;
    const int length = 31 - __builtin_clz(n << 6 | (~s & 63)), size = 1 << length, ones = (s & (size - 1)) + 1, r = turned & (size - 1);
    uint64_t one = ones == 64 ? ~0ull : (1ull << ones) - 1, all = 0;
    if (r)
        one = (one >> r | one << (size - r)) & (size == 64 ? ~0ull : (1ull << size) - 1);
    for (int i = 0; i < 64; i += size)
        all |= one << i;
    return wide ? all : (uint32_t)all;
}

typedef struct B2Said { uint64_t first, second; double fraction; } B2Said;
/// Calls a function with six numbers, and takes all in which it can answer.
__attribute__((naked, noinline, used)) static void b2_call_out(const uint64_t *x, uintptr_t function, B2Said *said)
{
    __asm__("pushq %rbp\n movq %rsp, %rbp\n pushq %rdx\n subq $8, %rsp\n movq %rsi, %rax\n movq %rdi, %r11\n"
        "movq (%r11), %rdi\n movq 8(%r11), %rsi\n movq 16(%r11), %rdx\n movq 24(%r11), %rcx\n movq 32(%r11), %r8\n movq 40(%r11), %r9\n call *%rax\n"
        "movq -8(%rbp), %rcx\n movq %rax, (%rcx)\n movq %rdx, 8(%rcx)\n movsd %xmm0, 16(%rcx)\n leave\n ret\n");
}

static void b2_forget_registers(B2Machine *m)
{
    for (int i = 0; i < 18; i++)
        m->x[i] = 0xdead000000000000 | (uint64_t)i << 32 | 0xbad0bad0;
    for (int i = 0; i < 32; i++)
        if (i < 8 || i >= 16)
            m->d[i] = 0xdead000000000000 | (uint64_t)(32 + i) << 32 | 0xbad0bad0;
    m->n = m->z = m->c = m->v = false;
}

static void b2_leave_to_c(B2Machine *m, uintptr_t function)
{
    B2Said said = { 0 };
    if (m->sp & 15)
        b2_is_lost(m, "C is called with a stack that is not a multiple of 16", 0);
    b2_call_out(m->x, function, &said);
    b2_forget_registers(m);
    m->x[0] = said.first;
    m->x[1] = said.second;
    memcpy(&m->d[0], &said.fraction, 8);
}

B2_CALLED B2Pair b2_take_exit(uint64_t *registers, void *owner, uint32_t exit, char *frame);

/// What b2_exit_thunk() does on arm64.
static void b2_take_exit_simulated(B2Machine *m)
{
    uint64_t registers[33];
    for (int i = 0; i < 32; i++)
        registers[i] = i < 16 ? m->x[b2_number_of(i)] : m->d[b2_number_of(i)];
    registers[B2_GOES_ON] = 0;
    const uint64_t back = m->x[14];
    const B2Pair pair = b2_take_exit(registers, (void *)(uintptr_t)m->x[17], m->x[15], (char *)(uintptr_t)m->x[29]);
    b2_forget_registers(m);
    if (registers[B2_GOES_ON]) {
        for (int i = 0; i < 16; i++)
            m->x[b2_number_of(i)] = registers[i], m->d[b2_number_of(16 + i)] = registers[16 + i];
        m->pc = (const uint8_t *)(uintptr_t)registers[B2_GOES_ON];
        return;
    }
    m->x[0] = pair.first;
    m->x[1] = pair.second;
    m->pc = (const uint8_t *)(uintptr_t)back;
}

static void b2_follow_memory(B2Machine *m, uint32_t w)
{
    static const char *const names[2][4][4] = { { { "strb", "ldrb", "?", "ldrsb" }, { "strh", "ldrh", "?", "ldrsh" }, { "str", "ldr", "ldrsw", "?" }, { "str", "ldr", "?", "?" } }, { { "?", "?", "?", "?" }, { "?", "?", "?", "?" }, { "str", "ldr", "?", "?" }, { "str", "ldr", "?", "?" } } };
    static const char *const near_names[2][4][4] = { { { "sturb", "ldurb", "?", "ldursb" }, { "sturh", "ldurh", "?", "ldursh" }, { "stur", "ldur", "ldursw", "?" }, { "stur", "ldur", "?", "?" } }, { { "?", "?", "?", "?" }, { "?", "?", "?", "?" }, { "stur", "ldur", "?", "?" }, { "stur", "ldur", "?", "?" } } };
    const int size = w >> 30, is_float = w >> 26 & 1, opc = w >> 22 & 3, n = w >> 5 & 31, t = w & 31;
    const char letter = is_float ? (size == 3 ? 'd' : 's') : size == 3 || opc == 2 ? 'x' : 'w';
    char base[8], value[8];
    uint64_t at = n == 31 ? m->sp : m->x[n];
    b2_name(base, sizeof(base), n == 31 ? "sp" : "x%d", n);
    b2_name(value, sizeof(value), t == 31 && !is_float ? "%czr" : "%c%d", letter, t);
    if (n == 31 && m->sp & 15)
        b2_is_lost(m, "the stack is not a multiple of 16", w);
    if (w >> 24 & 1) {
        const uint32_t up = (w >> 10 & 4095) << size;
        at += up;
        if (up)
            b2_tell(w, "%s %s, [%s, #%u]", names[is_float][size][opc], value, base, up);
        else
            b2_tell(w, "%s %s, [%s]", names[is_float][size][opc], value, base);
    } else if (w >> 21 & 1) {
        const int r = w >> 16 & 31, shifts = w >> 12 & 1;
        if ((w >> 10 & 3) != 2 || (w >> 13 & 7) != 3)
            b2_is_lost(m, "an address of an unknown kind", w);
        at += (r == 31 ? 0 : m->x[r]) << (shifts ? size : 0);
        if (shifts)
            b2_tell(w, "%s %s, [%s, x%d, lsl #%d]", names[is_float][size][opc], value, base, r, size);
        else
            b2_tell(w, "%s %s, [%s, x%d]", names[is_float][size][opc], value, base, r);
    } else {
        const int distance = (int32_t)(w << 11) >> 23;
        if (w >> 10 & 3)
            b2_is_lost(m, "an address of an unknown kind", w);
        at += (int64_t)distance;
        if (distance)
            b2_tell(w, "%s %s, [%s, #%d]", near_names[is_float][size][opc], value, base, distance);
        else
            b2_tell(w, "%s %s, [%s]", near_names[is_float][size][opc], value, base);
    }
    void *place = (void *)(uintptr_t)at;
    if (is_float) {
        if (size < 2 || opc > 1)
            b2_is_lost(m, "a load of an unknown kind", w);
        if (opc) {
            m->d[t] = 0;
            memcpy(&m->d[t], place, 1 << size);
        } else {
            memcpy(place, &m->d[t], 1 << size);
        }
        return;
    }
    if (!opc) {
        const uint64_t v = t == 31 ? 0 : m->x[t];
        memcpy(place, &v, 1 << size);
        return;
    }
    uint64_t v = 0;
    memcpy(&v, place, 1 << size);
    if (opc >= 2) {
        const int up = 64 - (8 << size);
        if (size == 3 || (opc == 3 && size == 2))
            b2_is_lost(m, "a load of an unknown kind", w);
        v = (uint64_t)((int64_t)(v << up) >> up);
        if (opc == 3)
            v = (uint32_t)v;
    }
    if (t != 31)
        m->x[t] = v;
}

static void b2_follow_pair(B2Machine *m, uint32_t w)
{
    const int is_float = w >> 26 & 1, loads = w >> 22 & 1, kind = w >> 23 & 3, t = w & 31, u = w >> 10 & 31, n = w >> 5 & 31, distance = ((int32_t)(w << 10) >> 25) * 8;
    uint64_t *of = is_float ? m->d : m->x, before = n == 31 ? m->sp : m->x[n], at = kind == 1 ? before : before + distance;
    const char letter = is_float ? 'd' : 'x';
    char base[8], first[8], second[8];
    if ((w >> 30) != (is_float ? 1 : 2) || !kind)
        b2_is_lost(m, "a pair of an unknown kind", w);
    b2_name(base, sizeof(base), n == 31 ? "sp" : "x%d", n);
    b2_name(first, sizeof(first), t == 31 && !is_float ? "xzr" : "%c%d", letter, t);
    b2_name(second, sizeof(second), u == 31 && !is_float ? "xzr" : "%c%d", letter, u);
    if (kind == 2 && !distance)
        b2_tell(w, "%s %s, %s, [%s]", loads ? "ldp" : "stp", first, second, base);
    else
        b2_tell(w, kind == 2 ? "%s %s, %s, [%s, #%d]" : kind == 3 ? "%s %s, %s, [%s, #%d]!" : "%s %s, %s, [%s], #%d", loads ? "ldp" : "stp", first, second, base, distance);
    uint64_t *place = (uint64_t *)(uintptr_t)at;
    if (loads) {
        if (t == u)
            b2_is_lost(m, "a pair is read into one register", w);
        const uint64_t v[2] = { place[0], place[1] };
        if (t != 31 || is_float)
            of[t] = v[0];
        if (u != 31 || is_float)
            of[u] = v[1];
    } else {
        const uint64_t v[2] = { t == 31 && !is_float ? 0 : of[t], u == 31 && !is_float ? 0 : of[u] };
        memcpy(place, v, 16);
    }
    if (kind != 2) {
        if (n == 31)
            m->sp = before + distance;
        else
            m->x[n] = before + distance;
    }
}

static double b2_as_double(uint64_t bits) { double v; memcpy(&v, &bits, 8); return v; }
static uint64_t b2_as_bits(double v) { uint64_t bits; memcpy(&bits, &v, 8); return bits; }

static void b2_follow_fraction(B2Machine *m, uint32_t w)
{
    const int d = w & 31, n = w >> 5 & 31, r = w >> 16 & 31;
    const double left = b2_as_double(m->d[n]), right = b2_as_double(m->d[r]);
    if ((w & 0xffffffe0) == 0x2f00e400) {
        b2_tell(w, "movi d%d, #0000000000000000", d);
        m->d[d] = 0;
    } else if ((w & 0xffe01fe0) == 0x1e601000) {
        const uint64_t bits = w >> 13 & 0xff, high = bits >> 6 & 1;
        m->d[d] = (bits >> 7) << 63 | (high ? 0x0ffull : 0x100ull) << 54 | (bits & 0x3f) << 48;
        b2_tell(w, "fmov d%d, #%.8f", d, b2_as_double(m->d[d]));
    } else if ((w & 0xffe0fc00) == 0x1e602800) {
        b2_tell(w, "fadd d%d, d%d, d%d", d, n, r);
        m->d[d] = b2_as_bits(left + right);
    } else if ((w & 0xffe0fc00) == 0x1e603800) {
        b2_tell(w, "fsub d%d, d%d, d%d", d, n, r);
        m->d[d] = b2_as_bits(left - right);
    } else if ((w & 0xffe0fc00) == 0x1e600800) {
        b2_tell(w, "fmul d%d, d%d, d%d", d, n, r);
        m->d[d] = b2_as_bits(left * right);
    } else if ((w & 0xffe0fc00) == 0x1e601800) {
        b2_tell(w, "fdiv d%d, d%d, d%d", d, n, r);
        m->d[d] = b2_as_bits(left / right);
    } else if ((w & 0xfffffc00) == 0x1e614000) {
        b2_tell(w, "fneg d%d, d%d", d, n);
        m->d[d] = m->d[n] ^ 1ull << 63;
    } else if ((w & 0xfffffc00) == 0x1e61c000) {
        b2_tell(w, "fsqrt d%d, d%d", d, n);
        m->d[d] = b2_as_bits(__builtin_sqrt(left));
    } else if ((w & 0xfffffc00) == 0x1e604000) {
        b2_tell(w, "fmov d%d, d%d", d, n);
        m->d[d] = m->d[n];
    } else if ((w & 0xfffffc00) == 0x9e660000) {
        b2_tell(w, "fmov x%d, d%d", d, n);
        m->x[d] = m->d[n];
    } else if ((w & 0xfffffc00) == 0x9e670000) {
        b2_tell(w, "fmov d%d, x%d", d, n);
        m->d[d] = m->x[n];
    } else if ((w & 0xfffffc00) == 0x1e620000) {
        b2_tell(w, "scvtf d%d, w%d", d, n);
        m->d[d] = b2_as_bits((double)(int32_t)m->x[n]);
    } else if ((w & 0xfffffc00) == 0x1e630000) {
        b2_tell(w, "ucvtf d%d, w%d", d, n);
        m->d[d] = b2_as_bits((double)(uint32_t)m->x[n]);
    } else if ((w & 0xfffffc00) == 0x9e780000) {
        b2_tell(w, "fcvtzs x%d, d%d", d, n);
        m->x[d] = left != left ? 0 : left >= 0x1p63 ? INT64_MAX : left <= -0x1p63 ? (uint64_t)INT64_MIN : (uint64_t)(int64_t)left;
    } else if ((w & 0xfffffc00) == 0x1e780000) {
        b2_tell(w, "fcvtzs w%d, d%d", d, n);
        m->x[d] = (uint32_t)(left != left ? 0 : left >= 2147483647.0 ? INT32_MAX : left <= -2147483648.0 ? INT32_MIN : (int32_t)left);
    } else if ((w & 0xfffffc00) == 0x1e22c000) {
        float narrow;
        memcpy(&narrow, &m->d[n], 4);
        b2_tell(w, "fcvt d%d, s%d", d, n);
        m->d[d] = b2_as_bits(narrow);
    } else if ((w & 0xffe0fc17) == 0x1e602000) {
        const bool with_zero = w >> 3 & 1;
        const double other = with_zero ? 0 : right;
        if (with_zero)
            b2_tell(w, "fcmp d%d, #0.0", n);
        else
            b2_tell(w, "fcmp d%d, d%d", n, r);
        const bool none = left != left || other != other;
        m->n = !none && left < other;
        m->z = !none && left == other;
        m->c = none || left >= other;
        m->v = none;
    } else {
        b2_is_lost(m, "an unknown instruction", w);
    }
}

/// One instruction that is no jump.
static void b2_follow(B2Machine *m, uint32_t w)
{
    const bool wide = w >> 31;
    const int d = w & 31, n = w >> 5 & 31, r = w >> 16 & 31;
    const char l = wide ? 'x' : 'w';
    const uint64_t mask = wide ? ~0ull : UINT32_MAX, left = n == 31 ? 0 : m->x[n] & mask, right = r == 31 ? 0 : m->x[r] & mask;
    char to[8], first[8], second[8];
    uint64_t result;
    b2_name(to, sizeof(to), d == 31 ? "%czr" : "%c%d", l, d);
    b2_name(first, sizeof(first), n == 31 ? "%czr" : "%c%d", l, n);
    b2_name(second, sizeof(second), r == 31 ? "%czr" : "%c%d", l, r);

    if ((w & 0x3b000000) == 0x39000000 || (w & 0x3b000000) == 0x38000000) {
        b2_follow_memory(m, w);
        return;
    }
    if ((w & 0x3a000000) == 0x28000000) {
        b2_follow_pair(m, w);
        return;
    }
    if ((w & 0x7f000000) == 0x1e000000 || (w & 0xffffffe0) == 0x2f00e400) {
        b2_follow_fraction(m, w);
        return;
    }
    if ((w & 0x1f000000) == 0x10000000) {
        const int64_t distance = ((int64_t)(int32_t)(w << 8) >> 13) * 4 + (w >> 29 & 3);
        if (wide) {
            b2_tell(w, "adrp x%d, #%lld", d, (long long)distance * 4096);
            m->x[d] = ((uintptr_t)m->pc & ~4095ull) + distance * 4096;
        } else {
            b2_tell(w, "adr x%d, #%lld", d, (long long)distance);
            m->x[d] = (uintptr_t)m->pc + distance;
        }
        return;
    }
    if ((w & 0x1f800000) == 0x11000000) {
        const bool subtracts = w >> 30 & 1, flags = w >> 29 & 1, is_high = w >> 22 & 1;
        const uint64_t number = (uint64_t)(w >> 10 & 4095) << (is_high ? 12 : 0), from = n == 31 ? m->sp : left;
        char upper[16] = "";
        if (is_high)
            b2_name(upper, sizeof(upper), ", lsl #12");
        b2_tell(w, "%s%s %s, %s, #%u%s", subtracts ? "sub" : "add", flags ? "s" : "", d == 31 && !flags ? (wide ? "sp" : "wsp") : to, n == 31 ? (wide ? "sp" : "wsp") : first, w >> 10 & 4095, upper);
        result = b2_sum(m, from, number, subtracts, wide, flags);
        if (d != 31)
            m->x[d] = result;
        else if (!flags)
            m->sp = result;
        return;
    }
    if ((w & 0x1fe00000) == 0x0b200000) {
        static const char *const kinds[] = { "uxtb", "uxth", "uxtw", "uxtx", "sxtb", "sxth", "sxtw", "sxtx" };
        const bool subtracts = w >> 30 & 1, flags = w >> 29 & 1;
        const int kind = w >> 13 & 7, up = w >> 10 & 7;
        const uint64_t from = n == 31 ? m->sp : left, whole = r == 31 ? 0 : m->x[r];
        char shift[16] = "";
        if (!wide || (kind != 3 && kind != 6))
            b2_is_lost(m, "a sum of an unknown kind", w);
        if (up)
            b2_name(shift, sizeof(shift), " #%d", up);
        b2_tell(w, "%s%s %s, %s, %c%d, %s%s", subtracts ? "sub" : "add", flags ? "s" : "", d == 31 && !flags ? "sp" : to, n == 31 ? "sp" : first, kind == 3 ? 'x' : 'w', r, kinds[kind], shift);
        result = b2_sum(m, from, (kind == 3 ? whole : (uint64_t)(int64_t)(int32_t)whole) << up, subtracts, true, flags);
        if (d != 31)
            m->x[d] = result;
        else if (!flags)
            m->sp = result;
        return;
    }
    if ((w & 0x1f20fc00) == 0x0b000000 && !(w >> 22 & 3)) {
        const bool subtracts = w >> 30 & 1, flags = w >> 29 & 1;
        b2_tell(w, "%s%s %s, %s, %s", subtracts ? "sub" : "add", flags ? "s" : "", to, first, second);
        result = b2_sum(m, left, right, subtracts, wide, flags);
    } else if ((w & 0x1fe0fc00) == 0x0a000000) {
        static const char *const names[] = { "and", "orr", "eor", "ands" };
        const int kind = w >> 29 & 3;
        b2_tell(w, "%s %s, %s, %s", names[kind], to, first, second);
        if (kind == 3)
            b2_is_lost(m, "an unknown instruction", w);
        result = kind == 0 ? left & right : kind == 1 ? left | right : left ^ right;
    } else if ((w & 0x7fe0fc00) == 0x2a200000) {
        b2_tell(w, "orn %s, %s, %s", to, first, second);
        result = (left | ~right) & mask;
    } else if ((w & 0x1f800000) == 0x12000000) {
        static const char *const names[] = { "and", "orr", "eor", "ands" };
        const int kind = w >> 29 & 3;
        const uint64_t number = b2_pattern(w, wide);
        if (kind == 3 || d == 31)
            b2_is_lost(m, "an unknown instruction", w);
        b2_tell(w, "%s %s, %s, #0x%llx", names[kind], to, first, (unsigned long long)number);
        result = kind == 0 ? left & number : kind == 1 ? left | number : left ^ number;
    } else if ((w & 0x1f800000) == 0x12800000) {
        const int kind = w >> 29 & 3, up = (w >> 21 & 3) * 16;
        const uint64_t number = (uint64_t)(w >> 5 & 0xffff) << up;
        if (up)
            b2_tell(w, "%s %s, #%u, lsl #%d", kind == 0 ? "movn" : kind == 2 ? "movz" : "movk", to, w >> 5 & 0xffff, up);
        else
            b2_tell(w, "%s %s, #%u", kind == 0 ? "movn" : kind == 2 ? "movz" : "movk", to, w >> 5 & 0xffff);
        if (kind == 1)
            b2_is_lost(m, "an unknown instruction", w);
        result = kind == 0 ? ~number & mask : kind == 2 ? number : (m->x[d] & ~(0xffffull << up)) | number;
    } else if ((w & 0x1f800000) == 0x13000000) {
        const int kind = w >> 29 & 3, first_bit = w >> 16 & 63, last_bit = w >> 10 & 63, bits = wide ? 64 : 32;
        if ((kind != 0 && kind != 2) || (w >> 22 & 1) != wide)
            b2_is_lost(m, "an unknown instruction", w);
        b2_tell(w, "%s %s, %s, #%d, #%d", kind ? "ubfm" : "sbfm", to, first, first_bit, last_bit);
        if (last_bit >= first_bit) {
            const int count = last_bit - first_bit + 1;
            result = left >> first_bit;
            if (count < 64)
                result = kind ? result & ((1ull << count) - 1) : (uint64_t)((int64_t)(result << (64 - count)) >> (64 - count));
        } else {
            if (!kind)
                b2_is_lost(m, "an unknown instruction", w);
            result = (left & ((2ull << last_bit) - 1)) << (bits - first_bit);
        }
        result &= mask;
    } else if ((w & 0x7fe0f000) == 0x1ac02000 && (w >> 10 & 3) != 3) {
        static const char *const names[] = { "lslv", "lsrv", "asrv" };
        const int kind = w >> 10 & 3, count = right & (wide ? 63 : 31);
        b2_tell(w, "%s %s, %s, %s", names[kind], to, first, second);
        result = kind == 0 ? left << count : kind == 1 ? left >> count : wide ? (uint64_t)((int64_t)left >> count) : (uint64_t)(uint32_t)((int32_t)left >> count);
        result &= mask;
    } else if ((w & 0x7fe0fc00) == 0x1ac00c00) {
        b2_tell(w, "sdiv %s, %s, %s", to, first, second);
        if (!right)
            result = 0;
        else if (wide)
            result = (int64_t)right == -1 ? -left : (uint64_t)((int64_t)left / (int64_t)right);
        else
            result = (uint32_t)((int64_t)(int32_t)left / (int32_t)right);
    } else if ((w & 0x7fe00000) == 0x1b000000) {
        const int a = w >> 10 & 31;
        const uint64_t more = a == 31 ? 0 : m->x[a];
        if (a == 31)
            b2_tell(w, "%s %s, %s, %s, %czr", w >> 15 & 1 ? "msub" : "madd", to, first, second, l);
        else
            b2_tell(w, "%s %s, %s, %s, %c%d", w >> 15 & 1 ? "msub" : "madd", to, first, second, l, a);
        result = (w >> 15 & 1 ? more - left * right : more + left * right) & mask;
    } else if ((w & 0xffe0fc00) == 0x9b207c00) {
        b2_tell(w, "smaddl x%d, w%d, w%d, xzr", d, n, r);
        result = (uint64_t)((int64_t)(int32_t)left * (int32_t)right);
    } else if ((w & 0x7fe00c00) == 0x1a800400) {
        static const char *const names[] = { "eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "al", "nv" };
        b2_tell(w, "csinc %s, %s, %s, %s", to, first, second, names[w >> 12 & 15]);
        result = b2_is_true(m, w >> 12 & 15) ? left : (right + 1) & mask;
    } else {
        b2_is_lost(m, "an unknown instruction", w);
    }
    if (d != 31)
        m->x[d] = result;
}

static __attribute__((noinline)) void b2_run_code(B2Machine *m, const uint8_t *end)
{
    static const char *const names[] = { "eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "al", "nv" };
    while (m->pc != end) {
        const uint32_t w = get_u32(m->pc);
        if (m->pc == (const uint8_t *)(uintptr_t)b2_exit_thunk) {
            b2_take_exit_simulated(m);
            continue;
        }
        if ((w & 0x1c000000) == 0x14000000)
            m->jumps[m->jump_count++ % 8] = m->pc;
        if ((w & 0x7c000000) == 0x14000000) {
            const int64_t distance = (int64_t)(int32_t)(w << 6) >> 4;
            b2_tell(w, "%s #%lld", w >> 31 ? "bl" : "b", (long long)distance);
            if (w >> 31) {
                b2_leave_to_c(m, (uintptr_t)m->pc + distance);
                m->x[30] = (uintptr_t)m->pc + 4;
                m->pc += 4;
            } else {
                m->pc += distance;
            }
        } else if ((w & 0xff000010) == 0x54000000) {
            const int64_t distance = ((int64_t)(int32_t)(w << 8) >> 13) * 4;
            b2_tell(w, "b.%s #%lld", names[w & 15], (long long)distance);
            m->pc += b2_is_true(m, w & 15) ? distance : 4;
        } else if ((w & 0x7e000000) == 0x34000000) {
            const int64_t distance = ((int64_t)(int32_t)(w << 8) >> 13) * 4;
            const uint64_t v = (w & 31) == 31 ? 0 : w >> 31 ? m->x[w & 31] : (uint32_t)m->x[w & 31];
            b2_tell(w, "%s %c%d, #%lld", w >> 24 & 1 ? "cbnz" : "cbz", w >> 31 ? 'x' : 'w', w & 31, (long long)distance);
            m->pc += (v == 0) != (w >> 24 & 1) ? distance : 4;
        } else if ((w & 0xfffffc1f) == 0xd61f0000) {
            b2_tell(w, "br x%d", w >> 5 & 31);
            m->pc = (const uint8_t *)(uintptr_t)m->x[w >> 5 & 31];
        } else if ((w & 0xfffffc1f) == 0xd63f0000) {
            b2_tell(w, "blr x%d", w >> 5 & 31);
            b2_leave_to_c(m, m->x[w >> 5 & 31]);
            m->x[30] = (uintptr_t)m->pc + 4;
            m->pc += 4;
        } else if (w == 0xd65f03c0) {
            b2_tell(w, "ret x30");
            m->pc = (const uint8_t *)(uintptr_t)m->x[30];
        } else {
            b2_follow(m, w);
            m->pc += 4;
        }
    }
}

/// `code` begins with the three instructions that make the frame, so its size is known before it runs. The frame lies in this function's own.
B2_CALLED __attribute__((used, noinline, no_sanitize("address"))) B2Pair b2_simulate(const uint64_t *args, const uint8_t *code)
{
    static const uint8_t end[4];
    static bool has_asked;
    B2Machine m = { 0 };
    uint64_t size = 64;
    if (!has_asked) {
        const char *name = getenv("B2_WORDS");
        has_asked = true;
        b2_words = name ? fopen(name, "a") : NULL;
    }
    for (int i = 2; i < 4; i++) {
        const uint32_t w = get_u32(code + 4 * i);
        if ((w & 0xff8003ff) == 0xd10003ff)
            size += (uint64_t)(w >> 10 & 4095) << (w >> 22 & 1 ? 12 : 0);
    }
    uint8_t *frame = alloca(size + 32);
    for (int i = 0; i < 31; i++)
        m.x[i] = 0xcafe000000000000 | i;
    for (int i = 0; i < 32; i++)
        m.d[i] = 0xcafe000000000000 | (32 + i);
    memcpy(m.x, args, 6 * sizeof(uint64_t));
    m.x[29] = (uintptr_t)__builtin_frame_address(0);
    m.x[30] = (uintptr_t)end;
    m.sp = ((uintptr_t)frame + size + 15) & ~15ull;
    m.pc = code;
    const B2Machine before = m;
    b2_run_code(&m, end);
    for (int i = 0; i < 32; i++)
        if ((i >= 19 && i < 30 && m.x[i] != before.x[i]) || (i >= 8 && i < 16 && m.d[i] != before.d[i])) {
            fprintf(stderr, "simulate: the code at %p has changed %s%d of its caller\n", (const void *)code, i < 16 ? "d" : "x", i);
            abort();
        }
    if (m.sp != before.sp)
        b2_is_lost(&m, "the code ends with another stack", 0);
    if (b2_words)
        fflush(b2_words);
    return (B2Pair){ m.x[0], m.x[1] };
}

/// r11 is the address of the code to follow.
__attribute__((naked, used)) static void b2_simulate_entry(void)
{
    __asm__("pushq %rbp\n movq %rsp, %rbp\n subq $48, %rsp\n movq %rdi, (%rsp)\n movq %rsi, 8(%rsp)\n movq %rdx, 16(%rsp)\n movq %rcx, 24(%rsp)\n movq %r8, 32(%rsp)\n movq %r9, 40(%rsp)\n"
        "movq %rsp, %rdi\n movq %r11, %rsi\n call b2_simulate\n leave\n ret\n");
}

void b2_exit_thunk(void) { abort(); }

static void b2_write_simulated_entry(B2 *b)
{
    uint8_t entry[B2_ENTRY_BYTES] = { 0x49, 0xbb, [10] = 0x48, 0xb8, [20] = 0xff, 0xe0 };
    put_u64(entry + 2, b->code_home + b->code_count + B2_ENTRY_BYTES);
    put_u64(entry + 12, (uintptr_t)b2_simulate_entry);
    b2_bytes(b, entry, sizeof(entry));
}
