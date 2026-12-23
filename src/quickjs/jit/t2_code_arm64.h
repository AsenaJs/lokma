/// arm64, where no instruction holds 32 bits. A number is `movz` with its lower half and `movk` with its upper half. An address is `adrp`
/// with its page and `add` with the 12 bits inside of the page. A jump and a call have a distance of 26 bits, in instructions.

enum { T2_HOLE_LOWER, T2_HOLE_UPPER, T2_HOLE_PAGE, T2_HOLE_OFFSET, T2_HOLE_BRANCH };

#define T2_REACH (((uintptr_t)1 << 27) - 1)
#define T2_WAY_SIZE 16

static void t2_put_hole(uint8_t *at, uint8_t kind, uint64_t value)
{
    uint32_t bits;

    switch (kind) {
    case T2_HOLE_LOWER: bits = (value & 0xffff) << 5; break;
    case T2_HOLE_UPPER: bits = (value >> 16 & 0xffff) << 5; break;
    case T2_HOLE_PAGE: {
        uint64_t pages = (value >> 12) - ((uintptr_t)at >> 12);
        bits = (pages & 3) << 29 | (pages >> 2 & 0x7ffff) << 5;
        break;
    }
    case T2_HOLE_OFFSET: bits = (value & 0xfff) << 10; break;
    default: bits = (value - (uintptr_t)at) >> 2 & 0x3ffffff; break;
    }
    put_u32(at, get_u32(at) | bits);
}

/// `ldr x16, #8` and `br x16`, and the address behind them. A call may change x16.
static void t2_put_way(uint8_t *at, uint64_t to)
{
    put_u32(at, 0x58000050);
    put_u32(at + 4, 0xd61f0200);
    put_u64(at + 8, to);
}
