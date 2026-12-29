/// x86-64. A hole is a number of 32 bits, or the distance from its own address to the value.

enum { T2_HOLE_NUMBER, T2_HOLE_DISTANCE };

#define T2_REACH (((uintptr_t)1 << 31) - 1)
#define T2_WAY_SIZE 16

static void t2_put_hole(uint8_t *into, uintptr_t at, uint8_t kind, uint64_t value)
{
    put_u32(into, kind == T2_HOLE_DISTANCE ? value - at : value);
}

/// `jmp *0(%rip)`, and the address behind it.
static void t2_put_way(uint8_t *at, uint64_t to)
{
    static const uint8_t jump[] = { 0xff, 0x25, 0, 0, 0, 0 };
    memcpy(at, jump, sizeof(jump));
    put_u64(at + sizeof(jump), to);
}
