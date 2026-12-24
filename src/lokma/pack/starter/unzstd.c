#include <stddef.h>
#include <stdint.h>

/// A decoder of one zstd frame (RFC 8878) without dictionary, for the starter of a packed program. It needs no libc.
/// 32 bytes can be read behind `src_size`, as short copies may run over. Nothing is written behind `dst_size`, so frames
/// that stand one behind the other can be decoded at the same time. Each call needs a `Unzstd` of its own.

#define UNZSTD_BLOCK (128 * 1024)

typedef struct {
    uint64_t container;
    unsigned consumed;
    const uint8_t *ptr, *start;
} Back;

typedef struct {
    uint32_t base;
    uint16_t next;
    uint8_t bits, extra;
} Cell;

typedef struct {
    unsigned log;
    int is_set;
    Cell cell[512];
} Table;

typedef struct {
    Table ll, of, ml, weights;
    uint16_t huffman[1 << 11];
    unsigned huffman_bits;
    uint32_t repeat[3];
    uint32_t of_base[32];
    uint8_t of_extra[32];
    uint8_t literals[UNZSTD_BLOCK + 64];
} Unzstd;

static inline uint32_t le16(const uint8_t *at)
{
    return at[0] | at[1] << 8;
}

static inline uint32_t le24(const uint8_t *at)
{
    return le16(at) | (uint32_t)at[2] << 16;
}

static inline uint32_t le32(const uint8_t *at)
{
    uint32_t value;
    __builtin_memcpy(&value, at, 4);
    return value;
}

static inline uint64_t le64(const uint8_t *at)
{
    uint64_t value;
    __builtin_memcpy(&value, at, 8);
    return value;
}

static inline unsigned highest_bit(uint32_t value)
{
    return 31 - __builtin_clz(value);
}

static inline void copy16(uint8_t *to, const uint8_t *from)
{
    __builtin_memcpy(to, from, 16);
}

static void fill(uint8_t *to, uint8_t byte, size_t count)
{
    __asm__ volatile("rep stosb" : "+D"(to), "+c"(count) : "a"(byte) : "memory");
}

static void move(uint8_t *to, const uint8_t *from, size_t count)
{
    __asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(count) : : "memory");
}

static int back_init(Back *back, const uint8_t *src, size_t size)
{
    if (!size || !src[size - 1])
        return 0;
    unsigned padding = 8 - highest_bit(src[size - 1]);
    back->start = src;
    if (size >= 8) {
        back->ptr = src + size - 8;
        back->container = le64(back->ptr);
        back->consumed = padding;
        return 1;
    }
    back->ptr = src;
    back->container = 0;
    for (size_t i = 0; i < size; i++)
        back->container |= (uint64_t)src[i] << (8 * i);
    back->consumed = padding + (8 - size) * 8;
    return 1;
}

static inline uint32_t back_peek(const Back *back, unsigned count)
{
    return ((back->container << (back->consumed & 63)) >> 1) >> (63 - count);
}

static inline uint32_t back_read(Back *back, unsigned count)
{
    uint32_t value = back_peek(back, count);
    back->consumed += count;
    return value;
}

static inline void back_reload(Back *back)
{
    if (back->consumed > 64)
        return;
    size_t bytes = back->consumed >> 3;
    if (back->ptr < back->start + 8 && bytes > (size_t)(back->ptr - back->start))
        bytes = back->ptr - back->start;
    if (!bytes)
        return;
    back->ptr -= bytes;
    back->consumed -= bytes * 8;
    back->container = le64(back->ptr);
}

static int back_is_done(const Back *back)
{
    return back->ptr == back->start && back->consumed == 64;
}

/// Reads the description of a distribution. Returns the bytes that it takes, or 0.
static size_t read_distribution(const uint8_t *src, size_t size, int16_t *norm, unsigned *symbols, unsigned most_symbols, unsigned *log, unsigned most_log)
{
    size_t bit = 0;
#define PEEK(count) ((le32(src + (bit >> 3)) >> (bit & 7)) & ((1u << (count)) - 1))
    if (!size)
        return 0;
    *log = PEEK(4) + 5;
    bit += 4;
    if (*log > most_log)
        return 0;
    int remaining = (1 << *log) + 1, threshold = 1 << *log;
    unsigned width = *log + 1, symbol = 0;
    while (remaining > 1 && symbol < most_symbols) {
        if ((bit >> 3) >= size)
            return 0;
        int most = 2 * threshold - 1 - remaining, count;
        if ((int)(PEEK(width) & (threshold - 1)) < most) {
            count = PEEK(width) & (threshold - 1);
            bit += width - 1;
        } else {
            count = PEEK(width) & (2 * threshold - 1);
            if (count >= threshold)
                count -= most;
            bit += width;
        }
        count--;
        remaining -= count < 0 ? -count : count;
        norm[symbol++] = count;
        while (remaining < threshold) {
            width--;
            threshold >>= 1;
        }
        if (count)
            continue;
        for (;;) {
            unsigned run = PEEK(2);
            bit += 2;
            for (unsigned i = 0; i < run && symbol < most_symbols; i++)
                norm[symbol++] = 0;
            if (run < 3 || (bit >> 3) >= size)
                break;
        }
    }
#undef PEEK
    *symbols = symbol;
    size_t used = (bit + 7) >> 3;
    return remaining == 1 && used <= size ? used : 0;
}

static void build_table(Table *table, const int16_t *norm, unsigned symbols, unsigned log, const uint32_t *base, const uint8_t *extra)
{
    uint16_t next[256];
    uint8_t symbol_at[512];
    unsigned size = 1u << log, high = size - 1, step = (size >> 1) + (size >> 3) + 3, position = 0;
    for (unsigned s = 0; s < symbols; s++) {
        next[s] = norm[s] < 0 ? 1 : norm[s];
        if (norm[s] < 0)
            symbol_at[high--] = s;
    }
    for (unsigned s = 0; s < symbols; s++)
        for (int i = 0; i < norm[s]; i++) {
            symbol_at[position] = s;
            do
                position = (position + step) & (size - 1);
            while (position > high);
        }
    for (unsigned state = 0; state < size; state++) {
        unsigned s = symbol_at[state], value = next[s]++, bits = log - highest_bit(value);
        table->cell[state] = (Cell){ base ? base[s] : s, (value << bits) - size, bits, extra ? extra[s] : 0 };
    }
    table->log = log;
    table->is_set = 1;
}

static const int16_t default_ll[36] = { 4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1 };
static const int16_t default_ml[53] = { 1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1 };
static const int16_t default_of[29] = { 1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1 };

static const uint32_t ll_base[36] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 20, 22, 24, 28, 32, 40, 48, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536 };
static const uint8_t ll_extra[36] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
static const uint32_t ml_base[53] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 37, 39, 41, 43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195, 16387, 32771, 65539 };
static const uint8_t ml_extra[53] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };

static int set_table(Table *table, unsigned mode, const uint8_t **src, const uint8_t *end, const int16_t *fallback, unsigned fallback_symbols, unsigned fallback_log, unsigned most_symbols, unsigned most_log, const uint32_t *base, const uint8_t *extra)
{
    if (mode == 0) {
        build_table(table, fallback, fallback_symbols, fallback_log, base, extra);
    } else if (mode == 1) {
        if (*src >= end || **src >= most_symbols)
            return 0;
        unsigned s = *(*src)++;
        table->cell[0] = (Cell){ base[s], 0, 0, extra[s] };
        table->log = 0;
        table->is_set = 1;
    } else if (mode == 2) {
        int16_t norm[64];
        unsigned symbols, log;
        size_t used = read_distribution(*src, end - *src, norm, &symbols, most_symbols, &log, most_log);
        if (!used)
            return 0;
        *src += used;
        build_table(table, norm, symbols, log, base, extra);
    }
    return table->is_set;
}

/// Reads the description of a Huffman tree and builds its table. Returns the bytes that it takes, or 0.
static size_t read_tree(Unzstd *state, const uint8_t *src, size_t size)
{
    uint8_t weight[256];
    unsigned count = 0;
    size_t used;
    if (!size)
        return 0;
    if (src[0] >= 128) {
        count = src[0] - 127;
        used = 1 + (count + 1) / 2;
        if (used > size)
            return 0;
        for (unsigned i = 0; i < count; i++)
            weight[i] = i & 1 ? src[1 + i / 2] & 15 : src[1 + i / 2] >> 4;
    } else {
        used = 1 + src[0];
        if (used > size)
            return 0;
        int16_t norm[64];
        unsigned symbols, log;
        size_t header = read_distribution(src + 1, src[0], norm, &symbols, 13, &log, 6);
        Back back;
        if (!header || !back_init(&back, src + 1 + header, src[0] - header))
            return 0;
        Table *table = &state->weights;
        build_table(table, norm, symbols, log, NULL, NULL);
        unsigned state[2];
        state[0] = back_read(&back, log);
        state[1] = back_read(&back, log);
        back_reload(&back);
        for (unsigned turn = 0;; turn ^= 1) {
            if (count > 253)
                return 0;
            const Cell *cell = &table->cell[state[turn]];
            weight[count++] = cell->base;
            state[turn] = cell->next + back_read(&back, cell->bits);
            back_reload(&back);
            if (back.consumed > 64) {
                weight[count++] = table->cell[state[turn ^ 1]].base;
                break;
            }
        }
    }
    uint32_t total = 0;
    for (unsigned i = 0; i < count; i++) {
        if (weight[i] > 11)
            return 0;
        if (weight[i])
            total += 1u << (weight[i] - 1);
    }
    if (!total)
        return 0;
    unsigned bits = highest_bit(total) + 1;
    uint32_t rest = (1u << bits) - total;
    if (bits > 11 || (rest & (rest - 1)))
        return 0;
    weight[count++] = highest_bit(rest) + 1;
    uint32_t at = 0;
    for (unsigned w = 1; w <= bits; w++)
        for (unsigned s = 0; s < count; s++) {
            if (weight[s] != w)
                continue;
            uint16_t entry = s | (bits + 1 - w) << 8;
            for (uint32_t i = 0; i < 1u << (w - 1); i++)
                state->huffman[at++] = entry;
        }
    state->huffman_bits = bits;
    return used;
}

static inline void huffman_symbol(const uint16_t *huffman, Back *back, uint8_t **out, unsigned bits)
{
    uint16_t entry = huffman[back_peek(back, bits)];
    *(*out)++ = entry;
    back->consumed += entry >> 8;
}

static int huffman_streams(const Unzstd *state, const uint8_t *src, size_t size, uint8_t *out, size_t count, int is_four)
{
    const uint16_t *huffman = state->huffman;
    unsigned bits = state->huffman_bits;
    Back back[4];
    uint8_t *at[4], *end[4];
    int streams = is_four ? 4 : 1;
    if (is_four) {
        if (size < 10)
            return 0;
        size_t first = le16(src), second = le16(src + 2), third = le16(src + 4), segment = (count + 3) / 4;
        if (6 + first + second + third > size || 3 * segment > count)
            return 0;
        const uint8_t *from = src + 6;
        size_t length[4] = { first, second, third, size - 6 - first - second - third };
        for (int i = 0; i < 4; i++) {
            if (!back_init(&back[i], from, length[i]))
                return 0;
            from += length[i];
            at[i] = out + i * segment;
            end[i] = i == 3 ? out + count : at[i] + segment;
        }
        while (end[3] - at[3] >= 5 && back[0].ptr >= back[0].start + 8 && back[1].ptr >= back[1].start + 8 && back[2].ptr >= back[2].start + 8 && back[3].ptr >= back[3].start + 8) {
            for (int i = 0; i < 4; i++)
                back_reload(&back[i]);
            for (int k = 0; k < 5; k++) {
                huffman_symbol(huffman, &back[0], &at[0], bits);
                huffman_symbol(huffman, &back[1], &at[1], bits);
                huffman_symbol(huffman, &back[2], &at[2], bits);
                huffman_symbol(huffman, &back[3], &at[3], bits);
            }
        }
    } else {
        if (!back_init(&back[0], src, size))
            return 0;
        at[0] = out;
        end[0] = out + count;
    }
    for (int i = 0; i < streams; i++) {
        while (at[i] < end[i]) {
            back_reload(&back[i]);
            huffman_symbol(huffman, &back[i], &at[i], bits);
        }
        back_reload(&back[i]);
        if (!back_is_done(&back[i]))
            return 0;
    }
    return 1;
}

/// Reads the literals of a block. Returns the bytes that the section takes, or 0.
static size_t read_literals(Unzstd *state, const uint8_t *src, size_t size, const uint8_t **literals, size_t *count)
{
    if (size < 3)
        return 0;
    unsigned kind = src[0] & 3, format = src[0] >> 2 & 3;
    size_t header, regenerated, compressed;
    if (kind < 2) {
        header = format == 1 ? 2 : format == 3 ? 3 : 1;
        regenerated = header == 1 ? src[0] >> 3 : header == 2 ? le16(src) >> 4 : le24(src) >> 4;
        if (regenerated > UNZSTD_BLOCK)
            return 0;
        *count = regenerated;
        if (kind == 0) {
            if (header + regenerated > size)
                return 0;
            *literals = src + header;
            return header + regenerated;
        }
        if (header >= size)
            return 0;
        fill(state->literals, src[header], regenerated);
        *literals = state->literals;
        return header + 1;
    }
    if (format < 2) {
        header = 3;
        regenerated = le24(src) >> 4 & 0x3ff;
        compressed = le24(src) >> 14;
    } else if (format == 2) {
        header = 4;
        regenerated = le32(src) >> 4 & 0x3fff;
        compressed = le32(src) >> 18;
    } else {
        header = 5;
        regenerated = le32(src) >> 4 & 0x3ffff;
        compressed = (le32(src) >> 22) + ((size_t)src[4] << 10);
    }
    if (regenerated > UNZSTD_BLOCK || header + compressed > size)
        return 0;
    const uint8_t *from = src + header;
    size_t left = compressed;
    if (kind == 2) {
        size_t used = read_tree(state, from, left);
        if (!used)
            return 0;
        from += used;
        left -= used;
    } else if (!state->huffman_bits) {
        return 0;
    }
    if (!huffman_streams(state, from, left, state->literals, regenerated, format != 0))
        return 0;
    *literals = state->literals;
    *count = regenerated;
    return header + compressed;
}

typedef struct {
    size_t length, match, offset;
} Sequence;

typedef struct {
    const uint8_t *literals, *literal_end;
    uint8_t *start, *to, *limit;
} Output;

static inline int execute(Output *output, Sequence sequence)
{
    uint8_t *to = output->to;
    const uint8_t *literals = output->literals;
    size_t length = sequence.length, match = sequence.match, offset = sequence.offset;
    if (length > (size_t)(output->literal_end - literals) || length + match > (size_t)(output->limit - to) || !offset || offset > (size_t)(to - output->start) + length)
        return 0;
    if (__builtin_expect((size_t)(output->limit - to) - length - match < 32, 0)) {
        move(to, literals, length);
        output->literals = literals + length;
        move(to + length, to + length - offset, match);
        output->to = to + length + match;
        return 1;
    }
    copy16(to, literals);
    if (__builtin_expect(length > 16, 0))
        for (size_t done = 16; done < length; done += 16)
            copy16(to + done, literals + done);
    to += length;
    output->literals = literals + length;
    const uint8_t *from = to - offset;
    if (__builtin_expect(offset >= 16, 1)) {
        copy16(to, from);
        copy16(to + 16, from + 16);
        if (__builtin_expect(match > 32, 0))
            for (size_t done = 32; done < match; done += 16)
                copy16(to + done, from + done);
    } else if (offset == 1) {
        fill(to, *from, match);
    } else {
        for (size_t done = 0; done < match; done++)
            to[done] = from[done];
    }
    output->to = to + match;
    return 1;
}

/// How many sequences are decoded before the first is executed, so that what a match copies from can be fetched early.
#define UNZSTD_AHEAD 8

static int run_sequences(Unzstd *state, const uint8_t *src, size_t size, const uint8_t *literals, size_t literal_count, uint8_t *start, uint8_t **out, uint8_t *limit)
{
    const uint8_t *end = src + size;
    Output output = { literals, literals + literal_count, start, *out, limit };
    if (!size)
        return 0;
    uint32_t sequences = *src++;
    if (sequences >= 128) {
        if (sequences == 255) {
            sequences = le16(src) + 0x7f00;
            src += 2;
        } else {
            sequences = ((sequences - 128) << 8) + *src++;
        }
    }
    if (sequences) {
        if (src >= end)
            return 0;
        unsigned modes = *src++;
        if (!set_table(&state->ll, modes >> 6, &src, end, default_ll, 36, 6, 36, 9, ll_base, ll_extra)
            || !set_table(&state->of, modes >> 4 & 3, &src, end, default_of, 29, 5, 32, 8, state->of_base, state->of_extra)
            || !set_table(&state->ml, modes >> 2 & 3, &src, end, default_ml, 53, 6, 53, 9, ml_base, ml_extra))
            return 0;
        Back back;
        if (!back_init(&back, src, end - src))
            return 0;
        uint32_t ll_state = back_read(&back, state->ll.log);
        uint32_t of_state = back_read(&back, state->of.log);
        uint32_t ml_state = back_read(&back, state->ml.log);
        back_reload(&back);
        uint32_t first = state->repeat[0], second = state->repeat[1], third = state->repeat[2];
        Sequence queue[UNZSTD_AHEAD];
        size_t ahead = output.to - start;
        for (uint32_t i = 0; i < sequences; i++) {
            const Cell ll = state->ll.cell[ll_state], of = state->of.cell[of_state], ml = state->ml.cell[ml_state];
            uint32_t offset_value = of.base + back_read(&back, of.extra);
            back_reload(&back);
            size_t match = ml.base + back_read(&back, ml.extra);
            size_t length = ll.base + back_read(&back, ll.extra);
            back_reload(&back);
            uint32_t offset;
            if (of.extra > 1) {
                offset = offset_value - 3;
                third = second;
                second = first;
                first = offset;
            } else {
                uint32_t index = offset_value - 1 + (ll.base == 0);
                if (index == 0) {
                    offset = first;
                } else {
                    offset = index == 1 ? second : index == 2 ? third : first - 1;
                    if (index > 1)
                        third = second;
                    second = first;
                    first = offset;
                }
            }
            ahead += length;
            __builtin_prefetch(start + ahead - offset);
            ahead += match;
            if (i >= UNZSTD_AHEAD && !execute(&output, queue[i % UNZSTD_AHEAD]))
                return 0;
            queue[i % UNZSTD_AHEAD] = (Sequence){ length, match, offset };
            if (i + 1 < sequences) {
                ll_state = ll.next + back_read(&back, ll.bits);
                ml_state = ml.next + back_read(&back, ml.bits);
                of_state = of.next + back_read(&back, of.bits);
                back_reload(&back);
            }
        }
        for (uint32_t i = sequences < UNZSTD_AHEAD ? 0 : sequences - UNZSTD_AHEAD; i < sequences; i++)
            if (!execute(&output, queue[i % UNZSTD_AHEAD]))
                return 0;
        if (!back_is_done(&back))
            return 0;
        state->repeat[0] = first;
        state->repeat[1] = second;
        state->repeat[2] = third;
    }
    size_t rest = output.literal_end - output.literals;
    if (rest > (size_t)(limit - output.to))
        return 0;
    move(output.to, output.literals, rest);
    *out = output.to + rest;
    return 1;
}

/// 0 if `src` does not decode to exactly `dst_size` bytes.
static int unzstd(Unzstd *state, const uint8_t *src, size_t src_size, uint8_t *dst, size_t dst_size)
{
    const uint8_t *end = src + src_size;
    uint8_t *to = dst, *limit = dst + dst_size;
    if (src_size < 6 || le32(src) != 0xfd2fb528u)
        return 0;
    unsigned descriptor = src[4], single = descriptor >> 5 & 1, content = descriptor >> 6;
    unsigned dictionary = (descriptor & 3) == 3 ? 4 : descriptor & 3;
    src += 5 + !single + dictionary + (content == 0 ? single : 1u << content);
    for (unsigned code = 0; code < 32; code++) {
        state->of_base[code] = 1u << code;
        state->of_extra[code] = code;
    }
    state->repeat[0] = 1;
    state->repeat[1] = 4;
    state->repeat[2] = 8;
    state->huffman_bits = 0;
    state->ll.is_set = state->of.is_set = state->ml.is_set = 0;
    for (int last = 0; !last;) {
        if (end - src < 3)
            return 0;
        uint32_t header = le24(src);
        unsigned type = header >> 1 & 3;
        size_t size = header >> 3;
        last = header & 1;
        src += 3;
        if (type == 0) {
            if (size > (size_t)(end - src) || size > (size_t)(limit - to))
                return 0;
            move(to, src, size);
            to += size;
            src += size;
        } else if (type == 1) {
            if (src >= end || size > (size_t)(limit - to))
                return 0;
            fill(to, *src++, size);
            to += size;
        } else if (type == 2) {
            const uint8_t *literals;
            size_t count;
            if (size > (size_t)(end - src) || size > UNZSTD_BLOCK)
                return 0;
            size_t used = read_literals(state, src, size, &literals, &count);
            if (!used || !run_sequences(state, src + used, size - used, literals, count, dst, &to, limit))
                return 0;
            src += size;
        } else {
            return 0;
        }
    }
    return to == limit;
}
