/// Runs the static arm64 protocol fixture on x64 and stops on unsupported instructions.
#include <elf.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
typedef unsigned __int128 u128;
static uint64_t x[32], sp, pc;
static u128 v[32];
static bool N, Z, C, V;
static uint64_t count;

[[noreturn]] static void stop(const char *why, uint32_t w)
{
    fflush(stdout);
    fprintf(stderr, "arm64_run: %s: %08x at %#lx after %lu instructions, x29 %#lx, sp %#lx, x30 %#lx\n", why, w, pc, count, x[29], sp, x[30]);
    exit(1);
}
static uint32_t bits(uint32_t w, int from, int n) { return w >> from & ((1u << n) - 1); }
static int64_t sbits(uint32_t w, int from, int n) { return (int64_t)((uint64_t)w << (64 - from - n)) >> (64 - n); }
static uint64_t get(int r) { return r == 31 ? 0 : x[r]; }
static uint64_t getsp(int r) { return r == 31 ? sp : x[r]; }
static void set(int r, uint64_t value, bool sf) { if (r != 31) x[r] = sf ? value : (uint32_t)value; }
static void setsp(int r, uint64_t value, bool sf) { if (r == 31) sp = value; else set(r, value, sf); }
static uint64_t add(uint64_t a, uint64_t b, bool carry, bool sf, bool flags)
{
    if (!sf) a = (uint32_t)a, b = (uint32_t)b;
    u128 sum = (u128)a + b + carry;
    uint64_t r = sf ? (uint64_t)sum : (uint32_t)sum;
    if (flags) {
        int top = sf ? 63 : 31;
        N = r >> top & 1, Z = !r, C = sum >> (top + 1) & 1, V = (~(a ^ b) & (a ^ r)) >> top & 1;
    }
    return r;
}
static bool condition(int c)
{
    bool r;
    switch (c >> 1) {
    case 0: r = Z; break;
    case 1: r = C; break;
    case 2: r = N; break;
    case 3: r = V; break;
    case 4: r = C && !Z; break;
    case 5: r = N == V; break;
    case 6: r = N == V && !Z; break;
    default: return true;
    }
    return c & 1 ? !r : r;
}
static uint64_t shifted(uint64_t value, int type, int by, bool sf)
{
    int n = sf ? 64 : 32;
    if (!sf) value = (uint32_t)value;
    if (!by) return value;
    switch (type) {
    case 0: return sf ? value << by : (uint32_t)(value << by);
    case 1: return value >> by;
    case 2: return sf ? (uint64_t)((int64_t)value >> by) : (uint32_t)((int32_t)value >> by);
    default: return (value >> by | value << (n - by)) & (sf ? ~0ull : 0xffffffffull);
    }
}
static uint64_t extended(uint64_t value, int option, int by)
{
    static const int widths[] = { 8, 16, 32, 64 };
    int n = 64 - widths[option & 3];
    return (option & 4 ? (uint64_t)((int64_t)(value << n) >> n) : value << n >> n) << by;
}
/// DecodeBitMasks of the manual.
static void masks(uint32_t w, bool sf, uint64_t *wmask, uint64_t *tmask)
{
    int n = (int)bits(w, 22, 1), immr = (int)bits(w, 16, 6), imms = (int)bits(w, 10, 6), len = 31 - __builtin_clz((unsigned)(n << 6 | (~imms & 63)) | 0), size = 1 << len;
    int s = imms & (size - 1), r = immr & (size - 1), d = (s - r) & (size - 1);
    uint64_t all = size == 64 ? ~0ull : (1ull << size) - 1, welem = s == 63 ? ~0ull : (1ull << (s + 1)) - 1, telem = d == 63 ? ~0ull : (1ull << (d + 1)) - 1;
    if (r) welem = (welem >> r | welem << (size - r)) & all;
    *wmask = *tmask = 0;
    for (int i = 0; i < 64; i += size) *wmask |= welem << i, *tmask |= telem << i;
    if (!sf) *wmask = (uint32_t)*wmask, *tmask = (uint32_t)*tmask;
}
static void access_(uint32_t w, int size, bool vector, int opc, uint64_t at, int t)
{
    if (vector) {
        int log = (opc >> 1) << 2 | size;
        if (log > 4) stop("a load of a vector", w);
        if (opc & 1) { u128 value = 0; memcpy(&value, (void *)at, 1u << log); v[t] = value; }
        else memcpy((void *)at, &v[t], 1u << log);
        return;
    }
    if (opc == 0) { uint64_t value = get(t); memcpy((void *)at, &value, 1u << size); return; }
    uint64_t value = 0;
    if (size == 3 && opc != 1) { if (opc == 2) return; stop("a load", w); }
    memcpy(&value, (void *)at, 1u << size);
    int n = 64 - (8 << size);
    if (opc == 1) set(t, value, true);
    else set(t, (uint64_t)((int64_t)(value << n) >> n), opc == 2);
}
static void step(void)
{
    uint32_t w = *(uint32_t *)pc;
    uint64_t next = pc + 4;
    bool sf = w >> 31;
    int d = (int)bits(w, 0, 5), n = (int)bits(w, 5, 5), m = (int)bits(w, 16, 5);
    count++;
    if ((w & 0x7c000000) == 0x14000000) { if (sf) x[30] = next; next = pc + (uint64_t)sbits(w, 0, 26) * 4; }
    else if ((w & 0xff000010) == 0x54000000) { if (condition(d)) next = pc + (uint64_t)sbits(w, 5, 19) * 4; }
    else if ((w & 0x7e000000) == 0x34000000) { uint64_t value = sf ? get(d) : (uint32_t)get(d); if ((!value) != bits(w, 24, 1)) next = pc + (uint64_t)sbits(w, 5, 19) * 4; }
    else if ((w & 0x7e000000) == 0x36000000) { if ((get(d) >> (bits(w, 31, 1) << 5 | bits(w, 19, 5)) & 1) == bits(w, 24, 1)) next = pc + (uint64_t)sbits(w, 5, 14) * 4; }
    else if ((w & 0xff9ffc1f) == 0xd61f0000) { uint64_t to = get(n); if (bits(w, 21, 2) == 1) x[30] = next; else if (bits(w, 21, 2) == 3) stop("a jump", w); next = to; }
    else if (w == 0xd4000001) {
        if (x[8] == 93) { fflush(stdout); fprintf(stderr, "arm64_run: %lu instructions\n", count); exit((int)x[0]); }
        if (x[8] != 64) stop("a call of the system", w);
        x[0] = (uint64_t)write((int)x[0], (void *)x[1], x[2]);
    }
    else if ((w & 0xfffff01f) == 0xd503201f || (w & 0xfffff0ff) == 0xd50330bf) { }
    else if ((w & 0x1f000000) == 0x10000000) { int64_t by = (int64_t)((uint64_t)sbits(w, 5, 19) << 2 | bits(w, 29, 2)); set(d, sf ? (pc & ~4095ull) + (uint64_t)by * 4096 : pc + (uint64_t)by, true); }
    else if ((w & 0x1f800000) == 0x11000000) {
        uint64_t imm = (uint64_t)bits(w, 10, 12) << (bits(w, 22, 1) ? 12 : 0), a = getsp(n);
        uint64_t r = bits(w, 30, 1) ? add(a, ~imm, true, sf, bits(w, 29, 1)) : add(a, imm, false, sf, bits(w, 29, 1));
        if (bits(w, 29, 1)) set(d, r, sf); else setsp(d, r, sf);
    }
    else if ((w & 0x1f800000) == 0x12000000) {
        uint64_t mask, unused, a = get(n), r;
        masks(w, sf, &mask, &unused);
        int opc = (int)bits(w, 29, 2);
        r = opc == 1 ? a | mask : opc == 2 ? a ^ mask : a & mask;
        if (!sf) r = (uint32_t)r;
        if (opc == 3) N = r >> (sf ? 63 : 31) & 1, Z = !r, C = V = false, set(d, r, sf); else setsp(d, r, sf);
    }
    else if ((w & 0x1f800000) == 0x12800000) {
        int shift = (int)bits(w, 21, 2) * 16, opc = (int)bits(w, 29, 2);
        uint64_t imm = (uint64_t)bits(w, 5, 16) << shift;
        if (opc == 1) stop("a move", w);
        set(d, opc == 0 ? ~imm : opc == 2 ? imm : (get(d) & ~(0xffffull << shift)) | imm, sf);
    }
    else if ((w & 0x1f800000) == 0x13000000) {
        uint64_t wmask, tmask, src = get(n);
        int opc = (int)bits(w, 29, 2), r = (int)bits(w, 16, 6), s = (int)bits(w, 10, 6);
        masks(w, sf, &wmask, &tmask);
        uint64_t bottom = shifted(src, 3, r, sf) & wmask;
        if (opc == 1) set(d, (get(d) & ~tmask) | ((((get(d) & ~wmask) | bottom)) & tmask), sf);
        else set(d, ((opc == 0 && src >> s & 1 ? ~0ull : 0) & ~tmask) | (bottom & tmask), sf);
    }
    else if ((w & 0x7fa00000) == 0x13800000) { int by = (int)bits(w, 10, 6), size = sf ? 64 : 32; set(d, by ? shifted(get(m), 1, by, sf) | get(n) << (size - by) : get(m), sf); }
    else if ((w & 0x1f000000) == 0x0a000000) {
        uint64_t b = shifted(get(m), (int)bits(w, 22, 2), (int)bits(w, 10, 6), sf), a = get(n), r;
        if (bits(w, 21, 1)) b = ~b;
        int opc = (int)bits(w, 29, 2);
        r = opc == 1 ? a | b : opc == 2 ? a ^ b : a & b;
        if (!sf) r = (uint32_t)r;
        if (opc == 3) N = r >> (sf ? 63 : 31) & 1, Z = !r, C = V = false;
        set(d, r, sf);
    }
    else if ((w & 0x1f200000) == 0x0b000000) {
        uint64_t b = shifted(get(m), (int)bits(w, 22, 2), (int)bits(w, 10, 6), sf);
        set(d, bits(w, 30, 1) ? add(get(n), ~b, true, sf, bits(w, 29, 1)) : add(get(n), b, false, sf, bits(w, 29, 1)), sf);
    }
    else if ((w & 0x1fe00000) == 0x0b200000) {
        uint64_t b = extended(get(m), (int)bits(w, 13, 3), (int)bits(w, 10, 3)), a = getsp(n);
        uint64_t r = bits(w, 30, 1) ? add(a, ~b, true, sf, bits(w, 29, 1)) : add(a, b, false, sf, bits(w, 29, 1));
        if (bits(w, 29, 1)) set(d, r, sf); else setsp(d, r, sf);
    }
    else if ((w & 0x3fe00410) == 0x3a400000) {
        uint64_t b = bits(w, 11, 1) ? (uint64_t)m : get(m);
        if (condition((int)bits(w, 12, 4))) { if (bits(w, 30, 1)) add(get(n), ~b, true, sf, true); else add(get(n), b, false, sf, true); }
        else N = w >> 3 & 1, Z = w >> 2 & 1, C = w >> 1 & 1, V = w & 1;
    }
    else if ((w & 0x3fe00800) == 0x1a800000) {
        uint64_t b = get(m);
        if (condition((int)bits(w, 12, 4))) b = get(n);
        else { if (bits(w, 30, 1)) b = ~b; if (bits(w, 10, 1)) b++; }
        set(d, b, sf);
    }
    else if ((w & 0x7f000000) == 0x1b000000) {
        int a = (int)bits(w, 10, 5), op = (int)bits(w, 21, 3);
        bool minus = bits(w, 15, 1);
        uint64_t p;
        if (op == 0) p = get(n) * get(m);
        else if (op == 1) p = (uint64_t)((int64_t)(int32_t)get(n) * (int32_t)get(m));
        else if (op == 5) p = (uint64_t)(uint32_t)get(n) * (uint32_t)get(m);
        else if (op == 6 && !minus) p = (uint64_t)((u128)get(n) * get(m) >> 64), a = 31;
        else stop("a product", w);
        set(d, minus ? get(a) - p : get(a) + p, sf);
    }
    else if ((w & 0x7fe0f000) == 0x1ac02000) set(d, shifted(get(n), (int)bits(w, 10, 2), (int)(get(m) & (sf ? 63 : 31)), sf), sf);
    else if ((w & 0x7fe0fc00) == 0x1ac00800) { uint64_t b = sf ? get(m) : (uint32_t)get(m), a = sf ? get(n) : (uint32_t)get(n); set(d, b ? a / b : 0, sf); }
    else if ((w & 0x3a000000) == 0x28000000) {
        bool vector = bits(w, 26, 1), load = bits(w, 22, 1);
        int opc = (int)bits(w, 30, 2), mode = (int)bits(w, 23, 2), log = vector ? 2 + opc : opc == 2 ? 3 : 2, t2 = (int)bits(w, 10, 5);
        if (!vector && opc & 1) stop("a pair", w);
        uint64_t base = getsp(n), by = (uint64_t)sbits(w, 15, 7) << log, at = mode == 1 ? base : base + by;
        if (n == 31 && sp & 15) stop("the stack pointer is not a multiple of 16", w);
        if (mode & 1) setsp(n, base + by, true);
        for (int i = 0; i < 2; i++) {
            void *place = (void *)(at + ((uint64_t)i << log));
            int t = i ? t2 : d;
            if (vector) { if (load) { u128 value = 0; memcpy(&value, place, 1u << log); v[t] = value; } else memcpy(place, &v[t], 1u << log); }
            else if (load) { uint64_t value = 0; memcpy(&value, place, 1u << log); set(t, value, true); }
            else { uint64_t value = get(t); memcpy(place, &value, 1u << log); }
        }
    }
    else if ((w & 0x3b000000) == 0x39000000 || (w & 0x3b000000) == 0x38000000) {
        int size = (int)bits(w, 30, 2), opc = (int)bits(w, 22, 2);
        bool vector = bits(w, 26, 1);
        int log = vector ? (opc >> 1) << 2 | size : size;
        uint64_t at = getsp(n);
        if (n == 31 && sp & 15) stop("the stack pointer is not a multiple of 16", w);
        if (bits(w, 24, 1)) at += (uint64_t)bits(w, 10, 12) << log;
        else if (bits(w, 21, 1)) { if (bits(w, 10, 2) != 2) stop("a load", w); at += extended(get(m), (int)bits(w, 13, 3), bits(w, 12, 1) ? log : 0); }
        else {
            uint64_t by = (uint64_t)sbits(w, 12, 9);
            int mode = (int)bits(w, 10, 2);
            if (mode == 2) stop("a load", w);
            if (mode != 1) at += by;
            if (mode & 1) setsp(n, getsp(n) + by, true);
        }
        access_(w, size, vector, opc, at, d);
    }
    else if ((w & 0x3ffffc00) == 0x089ffc00 || (w & 0x3ffffc00) == 0x08dffc00) {
        int size = (int)bits(w, 30, 2);
        access_(w, size, false, bits(w, 22, 1), getsp(n), d);
    }
    else if ((w & 0xfffffc00) == 0x9e660000) set(d, (uint64_t)v[n], true);
    else if ((w & 0xfffffc00) == 0x9e670000) v[d] = get(n);
    else if ((w & 0xffffffe0) == 0x6f00e400 || (w & 0xffffffe0) == 0x2f00e400 || (w & 0xffffffe0) == 0x4f000400) v[d] = 0;
    else stop("an unknown instruction", w);
    pc = next;
}
int main(int argc, char **argv)
{
    int file = argc > 1 ? open(argv[1], O_RDONLY) : -1;
    Elf64_Ehdr head;
    if (file < 0 || read(file, &head, sizeof(head)) != sizeof(head) || head.e_machine != EM_AARCH64) return fputs("arm64_run <a static arm64 program>\n", stderr), 2;
    for (int i = 0; i < head.e_phnum; i++) {
        Elf64_Phdr p;
        if (pread(file, &p, sizeof(p), (off_t)(head.e_phoff + (uint64_t)i * sizeof(p))) != sizeof(p)) return 2;
        if (p.p_type != PT_LOAD) continue;
        uint64_t from = p.p_vaddr & ~4095ull, to = (p.p_vaddr + p.p_memsz + 4095) & ~4095ull;
        if (mmap((void *)from, to - from, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)from) return 2;
        if (pread(file, (void *)p.p_vaddr, p.p_filesz, (off_t)p.p_offset) != (ssize_t)p.p_filesz) return 2;
    }
    char *stack = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stack == MAP_FAILED) return 2;
    sp = (uint64_t)stack + (1 << 20) - 64, pc = head.e_entry;
    for (;;) step();
}
