/// Reads a module, validates it and writes our form of its code, in one pass. The input is read where it lies: nothing here can run a script.
///
/// The operand stack exists only here. An operand is a slot of its own (`home`), a variable that nobody has written since, or a constant.
/// Only the first kind has been written by code, so `local.get` and constants cost nothing until an operation needs them in a slot.

typedef struct WasmBuffer {
    void *data;
    uint32_t count;
    uint32_t room;
} WasmBuffer;

/// `at` is its first slot among those of the operand stack. `value` is a constant, or the first slot of a variable.
typedef struct WasmOperand {
    uint64_t value;
    uint32_t at;
    uint8_t type;
    uint8_t kind;
} WasmOperand;
enum { WASM_HOME, WASM_LOCAL, WASM_CONST };

typedef struct WasmBlock {
    const uint8_t *params;
    const uint8_t *results;
    uint32_t param_count;
    uint32_t result_count;
    uint32_t height;
    /// The slots below the block.
    uint32_t top;
    /// The jumps that lead behind the block, and the one that leads to its `else`: places in WasmParser.patches, counted from 1.
    uint32_t patches;
    uint32_t to_else;
    /// The place of a loop in the code.
    uint32_t at;
    uint32_t stub;
    uint32_t stub_of;
    uint8_t kind;
    /// A jump lies behind the last operand of this block, so whatever is missing below it is assumed. A block that begins there is typed as
    /// strictly as any other, although nothing reaches it either (`is_buried`).
    bool is_open;
    bool is_buried;
} WasmBlock;
enum { WASM_BODY, WASM_BLOCK, WASM_LOOP, WASM_IF, WASM_ELSE };

/// A jump whose target is not known yet. `from` is what its distance is counted from.
typedef struct WasmPatch {
    uint32_t at;
    uint32_t from;
    uint32_t next;
    uint8_t kind;
} WasmPatch;
/// The distance is the field `d`, the number behind `a`, or the lower or upper half of a word of a table.
enum { WASM_IN_D, WASM_IN_N, WASM_IN_LOW, WASM_IN_HIGH };

typedef struct WasmParser {
    JSContext *ctx;
    const uint8_t *start;
    const uint8_t *at;
    const uint8_t *end;
    const char *error;
    uint32_t error_at;
    bool no_memory;
    /// The host wants the script to stop, and there is an exception. `work` counts what was done since it was asked.
    bool is_stopped;
    uint32_t work;
    WasmModule head;
#define X(name, type) WasmBuffer name;
    WASM_LISTS(X)
#undef X
    /// The type of the module under the number that the file gives it.
    WasmBuffer type_map;
    /// The types of the numbers that a constant expression keeps.
    WasmBuffer constants;
    /// How many bytes in front of the current place are not kept.
    uint32_t removed;
    uint32_t code_end;
    uint32_t bodies;
    uint32_t data_count;
    bool has_data_count;
    uint32_t function;
    bool in_function;

    WasmBuffer operands;
    WasmBuffer blocks;
    WasmBuffer patches;
    WasmBuffer locals;
    /// The first slot of each variable.
    WasmBuffer places;
    uint32_t base;
    /// The number of operands, their slots, and the most slots that there have been.
    uint32_t height;
    uint32_t top;
    uint32_t highest;
    /// So many operands at the bottom are known to be at home.
    uint32_t settled;
    /// The word that wrote the operand on top, if nothing came after it and its target can still be changed, and where its target stands in it.
    uint32_t last;
    uint8_t last_shift;
    uint32_t stubs;
    /// Nothing reaches the code that is read now, so none is written.
    bool is_dead;
    bool too_far;
    bool no_fusion;
} WasmParser;

#define TRY(condition) do { if (unlikely(condition)) return -1; } while (0)
#define WASM_ITEMS(p, name, type) ((type *)(p)->name.data)

static int wasm_fail(WasmParser *p, const char *text)
{
    if (!p->error) {
        p->error = text;
        p->error_at = p->at - p->start;
    }
    return -1;
}

/// Counts `units` of work, each a few nanoseconds, and asks from time to time whether to go on. A module may be large, and a few bytes of it can name
/// a type with a thousand values.
static int wasm_work(WasmParser *p, uint32_t units)
{
    p->work += units;
    if (likely(p->work < 1 << 16))
        return 0;
    p->work = 0;
    if (!__js_poll_interrupts(p->ctx))
        return 0;
    p->is_stopped = true;
    return wasm_fail(p, "stopped");
}

/// Room for `count` more items at the end of a list. NULL without memory, or if the host wants a stop.
static void *wasm_add_items(WasmParser *p, WasmBuffer *buffer, size_t size, uint32_t count)
{
    void *items;

    if (unlikely(wasm_work(p, count)))
        return NULL;
    if (unlikely(count > buffer->room - buffer->count)) {
        uint64_t room = (uint64_t)buffer->count + count;
        if (room < (uint64_t)buffer->room + buffer->room / 2)
            room = (uint64_t)buffer->room + buffer->room / 2;
        if (room < 16)
            room = 16;
        void *data = room > UINT32_MAX ? NULL : js_realloc_rt(p->ctx->rt, buffer->data, room * size);
        if (!data) {
            p->no_memory = true;
            wasm_fail(p, "out of memory");
            return NULL;
        }
        buffer->data = data;
        buffer->room = room;
    }
    items = (char *)buffer->data + size * buffer->count;
    buffer->count += count;
    return items;
}
#define WASM_ADD(p, name, type) ((type *)wasm_add_items(p, &(p)->name, sizeof(type), 1))

static int wasm_read_byte(WasmParser *p, uint8_t *value)
{
    if (p->at >= p->end)
        return wasm_fail(p, "unexpected end");
    *value = *p->at++;
    return 0;
}

static int wasm_read_u32(WasmParser *p, uint32_t *value)
{
    uint32_t result = 0;

    for (int shift = 0; shift < 35; shift += 7) {
        uint8_t byte;
        TRY(wasm_read_byte(p, &byte));
        if (shift == 28 && byte > 0x0f)
            return wasm_fail(p, "a number that is too long");
        result |= (uint32_t)(byte & 0x7f) << shift;
        if (!(byte & 0x80)) {
            *value = result;
            return 0;
        }
    }
    return wasm_fail(p, "a number that is too long");
}

/// A signed number of 32, 33 or 64 bits.
static int wasm_read_signed(WasmParser *p, int bits, int64_t *value)
{
    uint64_t result = 0;
    int shift = 0;
    uint8_t byte;

    do {
        TRY(wasm_read_byte(p, &byte));
        if (shift + 7 >= bits) {
            int used = bits - shift;
            int8_t rest = (int8_t)(byte << 1) >> used;
            if (byte & 0x80 || (rest != 0 && rest != -1))
                return wasm_fail(p, "a number that is too long");
        }
        result |= (uint64_t)(byte & 0x7f) << shift;
        shift += 7;
    } while (byte & 0x80);
    if (shift < 64 && byte & 0x40)
        result |= -((uint64_t)1 << shift);
    *value = (int64_t)result;
    return 0;
}

static int wasm_read_fixed(WasmParser *p, int size, uint64_t *value)
{
    if (p->end - p->at < size)
        return wasm_fail(p, "unexpected end");
    *value = size == 4 ? wasm_read_uint32_t(p->at) : wasm_read_uint64_t(p->at);
    p->at += size;
    return 0;
}

/// The number of items of a list, each of which takes at least one byte.
static int wasm_read_count(WasmParser *p, uint32_t most, uint32_t *count)
{
    TRY(wasm_read_u32(p, count));
    if (*count > most)
        return wasm_fail(p, "too many entries");
    if (*count > (size_t)(p->end - p->at))
        return wasm_fail(p, "unexpected end");
    return 0;
}

/// Where the next byte will lie in WasmModule.bytes.
static uint32_t wasm_kept_place(const WasmParser *p)
{
    return p->at - p->start - p->removed;
}

static bool wasm_is_utf8(const uint8_t *at, const uint8_t *end)
{
    while (at < end) {
        uint32_t c = *at++, least;
        int more;
        if (c < 0x80)
            continue;
        if (c >= 0xc2 && c < 0xe0) {
            more = 1;
            least = 0x80;
            c &= 0x1f;
        } else if (c >= 0xe0 && c < 0xf0) {
            more = 2;
            least = 0x800;
            c &= 0x0f;
        } else if (c >= 0xf0 && c < 0xf5) {
            more = 3;
            least = 0x10000;
            c &= 0x07;
        } else {
            return false;
        }
        if (end - at < more)
            return false;
        while (more--) {
            if ((*at & 0xc0) != 0x80)
                return false;
            c = c << 6 | (*at++ & 0x3f);
        }
        if (c < least || c > 0x10ffff || (c >= 0xd800 && c < 0xe000))
            return false;
    }
    return true;
}

static int wasm_read_name(WasmParser *p, WasmText *name)
{
    TRY(wasm_read_u32(p, &name->size));
    if (name->size > (size_t)(p->end - p->at))
        return wasm_fail(p, "unexpected end");
    TRY(wasm_work(p, name->size / 4));
    if (!wasm_is_utf8(p->at, p->at + name->size))
        return wasm_fail(p, "a name that is not UTF-8");
    name->at = wasm_kept_place(p);
    p->at += name->size;
    return 0;
}

static bool wasm_is_reference(uint8_t type)
{
    return type == WASM_FUNCREF || type == WASM_EXTERNREF;
}

static bool wasm_is_value_type(uint8_t type)
{
    return (type >= WASM_V128 && type <= WASM_I32) || wasm_is_reference(type);
}

static uint32_t wasm_width_of(const uint8_t *types, uint32_t count)
{
    uint32_t width = 0;
    for (uint32_t i = 0; i < count; i++)
        width += wasm_width(types[i]);
    return width;
}

static int wasm_read_type(WasmParser *p, uint8_t *type)
{
    TRY(wasm_read_byte(p, type));
    if (!wasm_is_value_type(*type)) {
        p->at--;
        return wasm_fail(p, "a type that is not supported");
    }
    p->head.has_values |= *type == WASM_EXTERNREF;
    return 0;
}

static int wasm_read_reference_type(WasmParser *p, uint8_t *type)
{
    TRY(wasm_read_type(p, type));
    return wasm_is_reference(*type) ? 0 : wasm_fail(p, "expected a reference type");
}

static int wasm_read_limits(WasmParser *p, WasmLimits *limits, uint32_t most, const char *too_large)
{
    uint8_t flags;

    TRY(wasm_read_byte(p, &flags));
    if (flags > 1)
        return wasm_fail(p, flags <= 3 ? "shared memory is not supported" : "limits that are not supported");
    limits->has_maximum = flags;
    limits->maximum = 0;
    TRY(wasm_read_u32(p, &limits->initial));
    if (flags)
        TRY(wasm_read_u32(p, &limits->maximum));
    if (limits->initial > most || (flags && most == WASM_MOST_DECLARED_PAGES && limits->maximum > most))
        return wasm_fail(p, too_large);
    if (flags && limits->maximum < limits->initial)
        return wasm_fail(p, "a maximum below the initial size");
    return 0;
}

/// A reference to a function can be taken: it gets a place in WasmInstance.funcs.
static void wasm_refer(WasmParser *p, uint32_t function, bool stays)
{
    WasmFuncDef *def = &WASM_ITEMS(p, funcs, WasmFuncDef)[function];

    def->stays |= stays;
    if (def->ref == WASM_NONE)
        def->ref = p->head.refs++;
}

static int wasm_read_function(WasmParser *p, uint32_t *function)
{
    TRY(wasm_read_u32(p, function));
    return *function < p->funcs.count ? 0 : wasm_fail(p, "a function that does not exist");
}

/// Validates a constant expression. Its bytes are evaluated when a module is instantiated.
static int wasm_read_constant(WasmParser *p, uint8_t type, uint32_t *place)
{
    uint8_t *stack = NULL, op;
    uint32_t height = 0, index;
    int64_t number;
    uint64_t bits;

    *place = wasm_kept_place(p);
    for (;;) {
        uint8_t gives;
        TRY(wasm_read_byte(p, &op));
        switch (op) {
        case 0x0b:
            if (height != 1 || stack[0] != type)
                return wasm_fail(p, "a constant expression of another type");
            return 0;
        case 0x23:
            TRY(wasm_read_u32(p, &index));
            if (index >= p->globals.count)
                return wasm_fail(p, "a global that does not exist");
            if (WASM_ITEMS(p, globals, WasmGlobalDef)[index].is_mutable)
                return wasm_fail(p, "a constant expression reads a mutable global");
            gives = WASM_ITEMS(p, globals, WasmGlobalDef)[index].type;
            break;
        case 0x41:
            TRY(wasm_read_signed(p, 32, &number));
            gives = WASM_I32;
            break;
        case 0x42:
            TRY(wasm_read_signed(p, 64, &number));
            gives = WASM_I64;
            break;
        case 0x43:
            TRY(wasm_read_fixed(p, 4, &bits));
            gives = WASM_F32;
            break;
        case 0x44:
            TRY(wasm_read_fixed(p, 8, &bits));
            gives = WASM_F64;
            break;
        case 0x6a:
        case 0x6b:
        case 0x6c:
        case 0x7c:
        case 0x7d:
        case 0x7e:
            gives = op < 0x7c ? WASM_I32 : WASM_I64;
            if (height < 2 || stack[height - 1] != gives || stack[height - 2] != gives)
                return wasm_fail(p, "a constant expression of another type");
            height -= 2;
            break;
        case 0xfd:
            TRY(wasm_read_u32(p, &index));
            if (index != 12)
                return wasm_fail(p, "an instruction that is not constant");
            TRY(wasm_read_fixed(p, 8, &bits));
            TRY(wasm_read_fixed(p, 8, &bits));
            gives = WASM_V128;
            break;
        case 0xd0:
            TRY(wasm_read_reference_type(p, &gives));
            break;
        case 0xd2:
            TRY(wasm_read_function(p, &index));
            wasm_refer(p, index, true);
            gives = WASM_FUNCREF;
            break;
        default:
            p->at--;
            return wasm_fail(p, "an instruction that is not constant");
        }
        p->constants.count = height;
        TRY(!WASM_ADD(p, constants, uint8_t));
        stack = WASM_ITEMS(p, constants, uint8_t);
        stack[height++] = gives;
        p->head.constant_depth = max_uint32(p->head.constant_depth, height);
    }
}

/// The slot of its own that an operand has, whether its value is there or not.
static uint32_t wasm_home(const WasmParser *p, const WasmOperand *operand)
{
    return p->base + operand->at;
}

/// The slot of the operand that is pushed next.
static uint32_t wasm_top(const WasmParser *p)
{
    return p->base + p->top;
}

static uint64_t wasm_word(uint32_t op, uint32_t a, uint32_t b, uint32_t d)
{
    return op | (uint64_t)a << 16 | (uint64_t)(uint16_t)b << 32 | (uint64_t)(uint16_t)d << 48;
}

static uint64_t wasm_word_n(uint32_t op, uint32_t a, uint32_t n)
{
    return op | (uint64_t)a << 16 | (uint64_t)n << 32;
}

/// Adds a word to the code, unless nothing reaches it.
static int wasm_emit(WasmParser *p, uint64_t word)
{
    p->last = WASM_NONE;
    if (p->is_dead)
        return 0;
    uint64_t *at = WASM_ADD(p, code, uint64_t);
    TRY(!at);
    *at = word;
    return 0;
}

static int wasm_emit_constant(WasmParser *p, uint32_t slot, uint64_t value)
{
    if (value <= UINT32_MAX)
        return wasm_emit(p, wasm_word_n(WASM_OP_const32, slot, value));
    if ((uint64_t)(int64_t)(int32_t)value == value)
        return wasm_emit(p, wasm_word_n(WASM_OP_const32s, slot, value));
    TRY(wasm_emit(p, wasm_word_n(WASM_OP_const64, slot, 0)));
    return wasm_emit(p, value);
}

/// Writes an operand into a slot. A constant of 128 bits is no operand of its own: it has been written where it was named.
static int wasm_emit_move(WasmParser *p, const WasmOperand *operand, uint32_t slot)
{
    uint32_t from = operand->kind == WASM_LOCAL ? operand->value : wasm_home(p, operand);

    if (operand->kind == WASM_CONST)
        return wasm_emit_constant(p, slot, operand->value);
    return from == slot ? 0 : wasm_emit(p, wasm_word(operand->type == WASM_V128 ? WASM_OP_move128 : WASM_OP_move, from, 0, slot));
}

/// The slot in which an operation finds an operand.
static int wasm_slot(WasmParser *p, const WasmOperand *operand, uint32_t *slot)
{
    *slot = operand->kind == WASM_LOCAL ? operand->value : wasm_home(p, operand);
    return operand->kind == WASM_CONST ? wasm_emit_constant(p, *slot, operand->value) : 0;
}

/// Brings the operand at `position` home.
static int wasm_settle(WasmParser *p, uint32_t position)
{
    WasmOperand *operand = &WASM_ITEMS(p, operands, WasmOperand)[position];

    if (operand->kind == WASM_HOME)
        return 0;
    TRY(wasm_emit_move(p, operand, wasm_home(p, operand)));
    operand->kind = WASM_HOME;
    return 0;
}

static int wasm_settle_from(WasmParser *p, uint32_t position)
{
    for (uint32_t i = max_uint32(position, p->settled); i < p->height; i++)
        TRY(wasm_settle(p, i));
    if (position <= p->settled)
        p->settled = p->height;
    return 0;
}

static int wasm_push_operand(WasmParser *p, uint8_t type, uint8_t kind, uint64_t value)
{
    if (p->height == p->operands.count)
        TRY(!WASM_ADD(p, operands, WasmOperand));
    WASM_ITEMS(p, operands, WasmOperand)[p->height] = (WasmOperand){ .value = value, .at = p->top, .type = type, .kind = kind };
    if (kind == WASM_HOME && p->settled == p->height)
        p->settled++;
    p->height++;
    p->top += wasm_width(type);
    if (p->top > p->highest) {
        p->highest = p->top;
        if (p->base + p->highest > UINT16_MAX)
            return wasm_fail(p, "a function with too many variables and operands");
    }
    return 0;
}

static int wasm_push(WasmParser *p, uint8_t type)
{
    return wasm_push_operand(p, type, WASM_HOME, 0);
}

static int wasm_push_all(WasmParser *p, const uint8_t *types, uint32_t count)
{
    TRY(wasm_work(p, count));
    for (uint32_t i = 0; i < count; i++)
        TRY(wasm_push(p, types[i]));
    return 0;
}

static WasmBlock *wasm_block(const WasmParser *p, uint32_t depth)
{
    return &WASM_ITEMS(p, blocks, WasmBlock)[p->blocks.count - 1 - depth];
}

static int wasm_pop(WasmParser *p, uint8_t type, WasmOperand *operand)
{
    if (p->height == wasm_block(p, 0)->height) {
        if (!wasm_block(p, 0)->is_open)
            return wasm_fail(p, "an operand is missing");
        *operand = (WasmOperand){ .at = p->top, .type = type };
        return 0;
    }
    *operand = WASM_ITEMS(p, operands, WasmOperand)[--p->height];
    p->top = operand->at;
    if (p->settled > p->height)
        p->settled = p->height;
    if (operand->type != type && operand->type != WASM_ANY && type != WASM_ANY)
        return wasm_fail(p, "an operand of another type");
    return 0;
}

/// Pops operands that an operation wants side by side, and gives the slot of the first one.
static int wasm_pop_all(WasmParser *p, const uint8_t *types, uint32_t count, uint32_t *slot)
{
    uint32_t block_height = wasm_block(p, 0)->height, first;
    WasmOperand operand;

    TRY(wasm_work(p, count));
    first = p->height - block_height >= count ? p->height - count : block_height;
    for (uint32_t i = first; i < p->height; i++)
        TRY(wasm_settle(p, i));
    for (uint32_t i = count; i-- > 0;)
        TRY(wasm_pop(p, types[i], &operand));
    *slot = wasm_top(p);
    return 0;
}

/// An operation whose result becomes the operand on top. Another target can be given to it later.
static int wasm_emit_value(WasmParser *p, uint32_t op, uint32_t a, uint32_t b, uint8_t type)
{
    TRY(wasm_emit(p, wasm_word(op, a, b, wasm_top(p))));
    p->last = p->is_dead ? WASM_NONE : p->code.count - 1;
    p->last_shift = 48;
    return wasm_push(p, type);
}

static int wasm_emit_value_n(WasmParser *p, uint32_t op, uint32_t n, uint8_t type)
{
    TRY(wasm_emit(p, wasm_word_n(op, wasm_top(p), n)));
    p->last = p->is_dead ? WASM_NONE : p->code.count - 1;
    p->last_shift = 16;
    return wasm_push(p, type);
}

/// The word that has written this operand, if it can still be changed.
static uint64_t *wasm_maker(WasmParser *p, const WasmOperand *operand)
{
    uint64_t *word;

    if (p->last == WASM_NONE || operand->kind != WASM_HOME)
        return NULL;
    word = &WASM_ITEMS(p, code, uint64_t)[p->last];
    return (uint16_t)(*word >> p->last_shift) == wasm_home(p, operand) ? word : NULL;
}

static uint32_t wasm_op_of(uint64_t word) { return (uint16_t)word; }
static uint32_t wasm_a_of(uint64_t word) { return (uint16_t)(word >> 16); }
static uint32_t wasm_b_of(uint64_t word) { return (uint16_t)(word >> 32); }
static uint32_t wasm_d_of(uint64_t word) { return (uint16_t)(word >> 48); }

static bool wasm_is_compare(uint32_t op)
{
    return op >= WASM_OP_eq32 && op <= WASM_OP_ge_u64_i;
}

/// The comparison that is true where this one is false.
static uint64_t wasm_opposite(uint64_t word)
{
    static const uint8_t others[] = { 1, 0, 4, 5, 2, 3, 7, 6, 14, 15, 12, 13, 10, 11, 8, 9 };
    uint32_t group = WASM_OP_eq64 - WASM_OP_eq32, op = wasm_op_of(word) - WASM_OP_eq32;
    uint32_t kind = op % group, base = WASM_OP_eq32 + op - kind;
    bool swaps = kind >= 2 && kind < 6;

    return wasm_word(base + others[kind], swaps ? wasm_b_of(word) : wasm_a_of(word), swaps ? wasm_a_of(word) : wasm_b_of(word), wasm_d_of(word));
}
_Static_assert(WASM_OP_eq64 - WASM_OP_eq32 == 16 && WASM_OP_jeq64 - WASM_OP_jeq32 == 16 && WASM_OP_jeq32 - WASM_OP_eq32 == 32, "comparisons and their jumps have one order");

static void wasm_set_distance(WasmParser *p, const WasmPatch *patch, uint32_t target)
{
    uint64_t *word = &WASM_ITEMS(p, code, uint64_t)[patch->at];
    int64_t distance = (int64_t)target - patch->from;

    switch (patch->kind) {
    case WASM_IN_D:
        if (distance != (int16_t)distance)
            p->too_far = true;
        *word = (*word & 0x0000ffffffffffffu) | (uint64_t)(uint16_t)distance << 48;
        break;
    case WASM_IN_N:
    case WASM_IN_HIGH:
        *word = (uint32_t)*word | (uint64_t)(uint32_t)distance << 32;
        break;
    case WASM_IN_LOW:
        *word = (*word & 0xffffffff00000000u) | (uint32_t)distance;
        break;
    }
}

/// Leads a jump to the label of a block, now or when its end is there.
static int wasm_aim(WasmParser *p, WasmBlock *block, uint32_t at, uint32_t from, uint8_t kind)
{
    WasmPatch patch = { .at = at, .from = from, .next = block->patches, .kind = kind }, *item;

    if (p->is_dead)
        return 0;
    if (block->kind == WASM_LOOP) {
        wasm_set_distance(p, &patch, block->at);
        return 0;
    }
    item = WASM_ADD(p, patches, WasmPatch);
    TRY(!item);
    *item = patch;
    block->patches = p->patches.count;
    return 0;
}

static void wasm_land(WasmParser *p, uint32_t patches)
{
    while (patches) {
        const WasmPatch *patch = &WASM_ITEMS(p, patches, WasmPatch)[patches - 1];
        wasm_set_distance(p, patch, p->code.count);
        patches = patch->next;
    }
    p->last = WASM_NONE;
}

/// A jump that is taken if the operand is true (`when`) or false. Gives its place and the kind of its distance.
static int wasm_emit_condition(WasmParser *p, const WasmOperand *operand, bool when, uint32_t *at, uint8_t *kind)
{
    uint64_t *maker = wasm_maker(p, operand), word;
    uint32_t slot;

    if (maker) {
        word = *maker;
        if (wasm_is_compare(wasm_op_of(word)) && !p->no_fusion) {
            if (!when)
                word = wasm_opposite(word);
            word += WASM_OP_jeq32 - WASM_OP_eq32;
            *kind = WASM_IN_D;
            goto replace;
        }
        if (wasm_op_of(word) == WASM_OP_eqz64 && !p->no_fusion) {
            word = wasm_word(when ? WASM_OP_jeq64_i : WASM_OP_jne64_i, wasm_a_of(word), 0, 0);
            *kind = WASM_IN_D;
            goto replace;
        }
        if (wasm_op_of(word) == WASM_OP_eqz32) {
            word = wasm_word_n(when ? WASM_OP_jz : WASM_OP_jnz, wasm_a_of(word), 0);
            *kind = WASM_IN_N;
            goto replace;
        }
    }
    TRY(wasm_slot(p, operand, &slot));
    TRY(wasm_emit(p, wasm_word_n(when ? WASM_OP_jnz : WASM_OP_jz, slot, 0)));
    *at = p->code.count - 1;
    *kind = WASM_IN_N;
    return 0;
replace:
    *maker = word;
    *at = p->last;
    p->last = WASM_NONE;
    return 0;
}

static const uint8_t *wasm_label(const WasmBlock *block, uint32_t *count)
{
    *count = block->kind == WASM_LOOP ? block->param_count : block->result_count;
    return block->kind == WASM_LOOP ? block->params : block->results;
}

/// Checks that the operands on top have these types and leaves them. Behind a jump what is missing is assumed.
static int wasm_check_top(WasmParser *p, const uint8_t *types, uint32_t count)
{
    uint32_t have = p->height - wasm_block(p, 0)->height;

    TRY(wasm_work(p, count));
    if (have < count && !wasm_block(p, 0)->is_open)
        return wasm_fail(p, "an operand is missing");
    for (uint32_t i = 0; i < count && i < have; i++) {
        uint8_t type = WASM_ITEMS(p, operands, WasmOperand)[p->height - 1 - i].type;
        if (type != types[count - 1 - i] && type != WASM_ANY)
            return wasm_fail(p, "an operand of another type");
    }
    return 0;
}

/// Whether a jump to this block needs code of its own: values that have to move, or the end of the function.
static bool wasm_needs_stub(const WasmParser *p, const WasmBlock *block)
{
    uint32_t count;

    if (p->is_dead)
        return false;
    if (block->kind == WASM_BODY)
        return true;
    wasm_label(block, &count);
    if (!count)
        return false;
    return p->height - count != block->height || p->settled < p->height;
}

/// Leaves the function with the values on top.
static int wasm_emit_return(WasmParser *p)
{
    const WasmOperand *operands = WASM_ITEMS(p, operands, WasmOperand);
    const WasmBlock *body = wasm_block(p, p->blocks.count - 1);
    uint32_t count = body->result_count, record = p->base - WASM_RECORD, first = p->height - count, slot;

    if (p->is_dead)
        return 0;
    if (count == 0)
        return wasm_emit(p, wasm_word(WASM_OP_ret, record, 0, 0));
    if (count == 1 && operands[first].type != WASM_V128) {
        TRY(wasm_slot(p, &operands[first], &slot));
        return wasm_emit(p, wasm_word(WASM_OP_ret1, record, slot, 0));
    }
    for (uint32_t i = first; i < p->height; i++)
        if (operands[i].kind != WASM_HOME)
            TRY(wasm_emit_move(p, &operands[i], wasm_home(p, &operands[i])));
    return wasm_emit(p, wasm_word(WASM_OP_retn, record, wasm_home(p, &operands[first]), wasm_width_of(body->results, count)));
}

/// Brings the values home that a jump takes along, if there are several, so that each jump moves them with one operation, however many jumps there
/// are. This comes before the jump and before its condition: it holds on both ways.
static int wasm_settle_values(WasmParser *p, uint32_t count)
{
    if (count > 1 && !p->is_dead)
        for (uint32_t i = p->height - count; i < p->height; i++)
            TRY(wasm_settle(p, i));
    return 0;
}

/// Jumps to the label of a block and takes the values on top along, which are at home if there are several. What this file knows about the operands
/// stays as it is.
static int wasm_emit_jump(WasmParser *p, WasmBlock *block)
{
    const uint8_t *types;
    uint32_t count, to;

    if (p->is_dead)
        return 0;
    if (block->kind == WASM_BODY)
        return wasm_emit_return(p);
    types = wasm_label(block, &count);
    to = p->base + block->top;
    if (count) {
        const WasmOperand *first = &WASM_ITEMS(p, operands, WasmOperand)[p->height - count];
        if (count == 1)
            TRY(wasm_emit_move(p, first, to));
        else if (wasm_home(p, first) != to)
            TRY(wasm_emit(p, wasm_word(WASM_OP_moves, wasm_home(p, first), to, wasm_width_of(types, count))));
    }
    TRY(wasm_emit(p, wasm_word_n(WASM_OP_jump, 0, 0)));
    return wasm_aim(p, block, p->code.count - 1, p->code.count - 1, WASM_IN_N);
}

/// Everything behind this place up to the end of the block is never reached.
static void wasm_bury(WasmParser *p)
{
    WasmBlock *block = wasm_block(p, 0);

    block->is_open = p->is_dead = true;
    p->height = block->height;
    p->top = block->top;
    p->settled = min_uint32(p->settled, p->height);
    p->last = WASM_NONE;
}

static int wasm_read_label(WasmParser *p, WasmBlock **block)
{
    uint32_t depth;

    TRY(wasm_read_u32(p, &depth));
    if (depth >= p->blocks.count)
        return wasm_fail(p, "a label that does not exist");
    *block = wasm_block(p, depth);
    return 0;
}

static int wasm_begin_block(WasmParser *p, uint8_t kind)
{
    WasmBlock block = { .kind = kind, .is_buried = p->is_dead }, *item;
    WasmOperand condition = { 0 };
    uint32_t slot, at = 0;
    uint8_t how = 0;

    if (p->at < p->end && (*p->at == 0x40 || (*p->at & 0xc0) == 0x40)) {
        if (*p->at != 0x40) {
            uint8_t type;
            block.results = p->at;
            block.result_count = 1;
            TRY(wasm_read_type(p, &type));
        } else {
            p->at++;
        }
    } else {
        int64_t index;
        TRY(wasm_read_signed(p, 33, &index));
        if (index < 0 || index >= p->type_map.count)
            return wasm_fail(p, "a type that does not exist");
        const WasmFuncType *type = &WASM_ITEMS(p, types, WasmFuncType)[WASM_ITEMS(p, type_map, uint32_t)[index]];
        block.params = WASM_ITEMS(p, type_bytes, uint8_t) + type->at;
        block.results = block.params + type->params;
        block.param_count = type->params;
        block.result_count = type->results;
    }
    if (kind == WASM_IF)
        TRY(wasm_pop(p, WASM_I32, &condition));
    TRY(wasm_check_top(p, block.params, block.param_count));
    if (p->settled < p->height)
        TRY(wasm_settle_from(p, 0));
    if (kind == WASM_IF && !p->is_dead) {
        TRY(wasm_emit_condition(p, &condition, false, &at, &how));
        WasmPatch *patch = WASM_ADD(p, patches, WasmPatch);
        TRY(!patch);
        *patch = (WasmPatch){ .at = at, .from = at, .kind = how };
        block.to_else = p->patches.count;
    }
    TRY(wasm_pop_all(p, block.params, block.param_count, &slot));
    block.height = p->height;
    block.top = p->top;
    block.at = p->code.count;
    p->last = WASM_NONE;
    item = WASM_ADD(p, blocks, WasmBlock);
    TRY(!item);
    *item = block;
    return wasm_push_all(p, block.params, block.param_count);
}

/// The results of a block are on top and nothing else, and they come home.
static int wasm_finish_block(WasmParser *p, const WasmBlock *block)
{
    TRY(wasm_check_top(p, block->results, block->result_count));
    if (p->height - block->height > block->result_count)
        return wasm_fail(p, "more operands than results at the end of a block");
    return block->kind == WASM_BODY ? 0 : wasm_settle_from(p, 0);
}

static int wasm_begin_else(WasmParser *p)
{
    WasmBlock *block = wasm_block(p, 0);

    if (block->kind != WASM_IF)
        return wasm_fail(p, "an else without an if");
    TRY(wasm_finish_block(p, block));
    if (!p->is_dead) {
        TRY(wasm_emit(p, wasm_word_n(WASM_OP_jump, 0, 0)));
        TRY(wasm_aim(p, block, p->code.count - 1, p->code.count - 1, WASM_IN_N));
    }
    wasm_land(p, block->to_else);
    block->to_else = 0;
    block->kind = WASM_ELSE;
    block->is_open = false;
    p->is_dead = block->is_buried;
    p->height = block->height;
    p->top = block->top;
    p->settled = min_uint32(p->settled, p->height);
    return wasm_push_all(p, block->params, block->param_count);
}

static int wasm_end_block(WasmParser *p)
{
    WasmBlock block = *wasm_block(p, 0);

    TRY(wasm_finish_block(p, &block));
    if (block.kind == WASM_BODY) {
        TRY(wasm_emit_return(p));
        p->blocks.count--;
        return 0;
    }
    if (block.kind == WASM_IF) {
        if (block.param_count != block.result_count || (block.param_count && memcmp(block.params, block.results, block.param_count)))
            return wasm_fail(p, "an if without an else that has a result");
        wasm_land(p, block.to_else);
    }
    wasm_land(p, block.patches);
    p->blocks.count--;
    p->is_dead = block.is_buried;
    p->height = block.height;
    p->top = block.top;
    p->settled = min_uint32(p->settled, p->height);
    return wasm_push_all(p, block.results, block.result_count);
}

static int wasm_branch_if(WasmParser *p)
{
    WasmBlock *block;
    WasmOperand condition;
    const uint8_t *types;
    uint32_t count, at = 0;
    uint8_t kind = 0;

    TRY(wasm_read_label(p, &block));
    TRY(wasm_pop(p, WASM_I32, &condition));
    types = wasm_label(block, &count);
    TRY(wasm_check_top(p, types, count));
    if (!p->is_dead) {
        TRY(wasm_settle_values(p, count));
        bool needs_stub = wasm_needs_stub(p, block);
        TRY(wasm_emit_condition(p, &condition, !needs_stub, &at, &kind));
        if (needs_stub) {
            TRY(wasm_emit_jump(p, block));
            wasm_set_distance(p, &(WasmPatch){ .at = at, .from = at, .kind = kind }, p->code.count);
            p->last = WASM_NONE;
        } else {
            TRY(wasm_aim(p, block, at, at, kind));
        }
    }
    if (wasm_block(p, 0)->is_open) {
        WasmOperand operand;
        for (uint32_t i = count; i-- > 0;)
            TRY(wasm_pop(p, types[i], &operand));
        return wasm_push_all(p, types, count);
    }
    return 0;
}

/// How many values the jumps of a table take along, by its first label, or 0 if there is something wrong with it, which is found later.
static uint32_t wasm_count_values(const WasmParser *p)
{
    WasmParser reader = { .ctx = p->ctx, .start = p->at, .at = p->at, .end = p->end };
    uint32_t depth, count;

    if (wasm_read_u32(&reader, &depth) || depth >= p->blocks.count)
        return 0;
    wasm_label(wasm_block(p, depth), &count);
    return p->height - wasm_block(p, 0)->height >= count ? count : 0;
}

static int wasm_branch_table(WasmParser *p)
{
    uint32_t count, slot = 0, at, arity = 0;
    WasmOperand index;

    TRY(wasm_read_count(p, WASM_MOST_BODY, &count));
    TRY(wasm_pop(p, WASM_I32, &index));
    TRY(wasm_settle_values(p, wasm_count_values(p)));
    if (!p->is_dead)
        TRY(wasm_slot(p, &index, &slot));
    at = p->code.count;
    TRY(wasm_emit(p, wasm_word_n(WASM_OP_jump_table, slot, count)));
    for (uint32_t i = 0; i < (count + 2) / 2; i++)
        TRY(wasm_emit(p, 0));
    p->stubs++;
    for (uint32_t i = 0; i <= count; i++) {
        WasmBlock *block;
        const uint8_t *types;
        uint32_t values;
        TRY(wasm_read_label(p, &block));
        types = wasm_label(block, &values);
        if (i == 0)
            arity = values;
        if (values != arity)
            return wasm_fail(p, "labels with different numbers of values");
        TRY(wasm_check_top(p, types, values));
        if (p->is_dead)
            continue;
        uint8_t half = i % 2 ? WASM_IN_HIGH : WASM_IN_LOW;
        uint32_t entry = at + 1 + i / 2;
        if (!wasm_needs_stub(p, block)) {
            TRY(wasm_aim(p, block, entry, at, half));
            continue;
        }
        if (block->stub_of != p->stubs) {
            block->stub_of = p->stubs;
            block->stub = p->code.count;
            TRY(wasm_emit_jump(p, block));
        }
        wasm_set_distance(p, &(WasmPatch){ .at = entry, .from = at, .kind = half }, block->stub);
    }
    wasm_bury(p);
    return 0;
}

static int wasm_write_local(WasmParser *p, uint32_t local, bool keeps)
{
    uint8_t type = WASM_ITEMS(p, locals, uint8_t)[local];
    uint32_t place = WASM_ITEMS(p, places, uint32_t)[local], kept;
    WasmOperand operand;
    uint64_t *maker;

    TRY(wasm_pop(p, type, &operand));
    kept = p->last;
    if (p->height - p->settled > 64) {
        TRY(wasm_settle_from(p, 0));
    } else {
        for (uint32_t i = p->settled; i < p->height; i++) {
            const WasmOperand *other = &WASM_ITEMS(p, operands, WasmOperand)[i];
            if (other->kind == WASM_LOCAL && other->value == place)
                TRY(wasm_settle(p, i));
        }
    }
    maker = p->last == kept ? wasm_maker(p, &operand) : NULL;
    if (maker) {
        *maker = (*maker & ~((uint64_t)UINT16_MAX << p->last_shift)) | (uint64_t)place << p->last_shift;
        p->last = WASM_NONE;
        operand = (WasmOperand){ .type = type, .kind = WASM_LOCAL, .value = place };
    } else {
        TRY(wasm_emit_move(p, &operand, place));
    }
    return keeps ? wasm_push_operand(p, type, operand.kind, operand.value) : 0;
}

static int wasm_read_local(WasmParser *p, uint32_t *local)
{
    TRY(wasm_read_u32(p, local));
    return *local < p->locals.count ? 0 : wasm_fail(p, "a variable that does not exist");
}

/// An instruction on numbers: what it takes and gives, its operation, the one with a small constant on the right, and the one for a
/// constant on the left. `swaps` changes the sides, for a comparison that has no operation of its own.
typedef struct WasmNumeric {
    uint16_t op;
    uint16_t with_constant;
    uint16_t constant_first;
    uint8_t takes;
    uint8_t gives;
    uint8_t count;
    bool swaps;
} WasmNumeric;

#define ONE(name, takes, gives) { WASM_OP_##name, 0, 0, takes, gives, 1, false }
#define TWO(name, takes, gives) { WASM_OP_##name, 0, 0, takes, gives, 2, false }
#define CONST_RIGHT(name, type) { WASM_OP_##name, WASM_OP_##name##_i, 0, type, type, 2, false }
#define EITHER(name, type) { WASM_OP_##name, WASM_OP_##name##_i, WASM_OP_##name##_i, type, type, 2, false }
#define LESS(name, bits, back, type) { WASM_OP_##name##bits, WASM_OP_##name##bits##_i, WASM_OP_##back##bits##_i, type, WASM_I32, 2, false }
#define MORE(name, bits, back, type) { WASM_OP_##back##bits, WASM_OP_##name##bits##_i, WASM_OP_##back##bits##_i, type, WASM_I32, 2, true }
#define INTEGER_COMPARES(bits, type) ONE(eqz##bits, type, WASM_I32), LESS(eq, bits, eq, type), LESS(ne, bits, ne, type), \
    LESS(lt_s, bits, gt_s, type), LESS(lt_u, bits, gt_u, type), MORE(gt_s, bits, lt_s, type), MORE(gt_u, bits, lt_u, type), \
    LESS(le_s, bits, ge_s, type), LESS(le_u, bits, ge_u, type), MORE(ge_s, bits, le_s, type), MORE(ge_u, bits, le_u, type)
#define FLOAT_COMPARES(bits, type) TWO(feq##bits, type, WASM_I32), TWO(fne##bits, type, WASM_I32), TWO(flt##bits, type, WASM_I32), \
    { WASM_OP_flt##bits, 0, 0, type, WASM_I32, 2, true }, TWO(fle##bits, type, WASM_I32), { WASM_OP_fle##bits, 0, 0, type, WASM_I32, 2, true }
#define INTEGER_WORK(bits, type) ONE(clz##bits, type, type), ONE(ctz##bits, type, type), ONE(popcnt##bits, type, type), \
    EITHER(add##bits, type), TWO(sub##bits, type, type), EITHER(mul##bits, type), \
    TWO(div_s##bits, type, type), TWO(div_u##bits, type, type), TWO(rem_s##bits, type, type), TWO(rem_u##bits, type, type), \
    EITHER(and##bits, type), EITHER(or##bits, type), EITHER(xor##bits, type), \
    CONST_RIGHT(shl##bits, type), CONST_RIGHT(shr_s##bits, type), CONST_RIGHT(shr_u##bits, type), CONST_RIGHT(rotl##bits, type), TWO(rotr##bits, type, type)
#define FLOAT_WORK(bits, type) ONE(fabs##bits, type, type), ONE(fneg##bits, type, type), ONE(fceil##bits, type, type), ONE(ffloor##bits, type, type), \
    ONE(ftrunc##bits, type, type), ONE(fnearest##bits, type, type), ONE(fsqrt##bits, type, type), TWO(fadd##bits, type, type), TWO(fsub##bits, type, type), \
    TWO(fmul##bits, type, type), TWO(fdiv##bits, type, type), TWO(fmin##bits, type, type), TWO(fmax##bits, type, type), TWO(fcopysign##bits, type, type)
#define CUTS(prefix, bits, type) ONE(prefix##bits##_s_f32, WASM_F32, type), ONE(prefix##bits##_u_f32, WASM_F32, type), \
    ONE(prefix##bits##_s_f64, WASM_F64, type), ONE(prefix##bits##_u_f64, WASM_F64, type)
#define CONVERSIONS(bits, type) ONE(convert_s32_f##bits, WASM_I32, type), ONE(convert_u32_f##bits, WASM_I32, type), \
    ONE(convert_s64_f##bits, WASM_I64, type), ONE(convert_u64_f##bits, WASM_I64, type)
/// The slot stays as it is, only its type changes: its operation is `exit`, which nobody runs there.
#define SAME(takes, gives) { WASM_OP_exit, 0, 0, takes, gives, 1, false }

/// The instructions 0x45 to 0xc4.
static const WasmNumeric wasm_numerics[] = {
    INTEGER_COMPARES(32, WASM_I32), INTEGER_COMPARES(64, WASM_I64), FLOAT_COMPARES(32, WASM_F32), FLOAT_COMPARES(64, WASM_F64),
    INTEGER_WORK(32, WASM_I32), INTEGER_WORK(64, WASM_I64), FLOAT_WORK(32, WASM_F32), FLOAT_WORK(64, WASM_F64),
    ONE(wrap, WASM_I64, WASM_I32), CUTS(trunc, 32, WASM_I32), ONE(extend32_64, WASM_I32, WASM_I64), SAME(WASM_I32, WASM_I64), CUTS(trunc, 64, WASM_I64),
    CONVERSIONS(32, WASM_F32), ONE(demote, WASM_F64, WASM_F32), CONVERSIONS(64, WASM_F64), ONE(promote, WASM_F32, WASM_F64),
    SAME(WASM_F32, WASM_I32), SAME(WASM_F64, WASM_I64), SAME(WASM_I32, WASM_F32), SAME(WASM_I64, WASM_F64),
    ONE(extend8_32, WASM_I32, WASM_I32), ONE(extend16_32, WASM_I32, WASM_I32),
    ONE(extend8_64, WASM_I64, WASM_I64), ONE(extend16_64, WASM_I64, WASM_I64), ONE(extend32_64, WASM_I64, WASM_I64),
};
_Static_assert(countof(wasm_numerics) == 0xc4 - 0x45 + 1, "one row for each instruction");
/// 0xfc and 0 to 7.
static const WasmNumeric wasm_saturating[] = { CUTS(sat, 32, WASM_I32), CUTS(sat, 64, WASM_I64) };
#undef ONE
#undef TWO
#undef CONST_RIGHT
#undef EITHER
#undef LESS
#undef MORE
#undef INTEGER_COMPARES
#undef FLOAT_COMPARES
#undef INTEGER_WORK
#undef FLOAT_WORK
#undef CUTS
#undef CONVERSIONS
#undef SAME

/// Whether a constant has room in the field `b`, as a number with a sign.
static bool wasm_is_small(const WasmOperand *operand, uint8_t type)
{
    int64_t value = type == WASM_I32 ? (int32_t)operand->value : (int64_t)operand->value;
    return operand->kind == WASM_CONST && value == (int16_t)value;
}

static int wasm_numeric(WasmParser *p, const WasmNumeric *work)
{
    WasmOperand left, right;
    uint32_t a, b;

    if (work->count == 1) {
        TRY(wasm_pop(p, work->takes, &left));
        if (work->op == WASM_OP_exit) {
            uint32_t kept = p->last;
            if (p->is_dead)
                return wasm_push(p, work->gives);
            TRY(wasm_push_operand(p, work->gives, left.kind, left.value));
            p->last = kept;
            return 0;
        }
        if (work->op == WASM_OP_eqz32) {
            uint64_t *maker = wasm_maker(p, &left);
            if (maker && wasm_is_compare(wasm_op_of(*maker))) {
                *maker = wasm_opposite(*maker);
                return wasm_push(p, WASM_I32);
            }
        }
        TRY(wasm_slot(p, &left, &a));
        return wasm_emit_value(p, work->op, a, 0, work->gives);
    }
    TRY(wasm_pop(p, work->takes, &right));
    TRY(wasm_pop(p, work->takes, &left));
    if (work->with_constant && wasm_is_small(&right, work->takes)) {
        TRY(wasm_slot(p, &left, &a));
        return wasm_emit_value(p, work->with_constant, a, right.value, work->gives);
    }
    if (work->constant_first && wasm_is_small(&left, work->takes)) {
        TRY(wasm_slot(p, &right, &b));
        return wasm_emit_value(p, work->constant_first, b, left.value, work->gives);
    }
    if (right.kind == WASM_CONST && (work->op == WASM_OP_sub32 || work->op == WASM_OP_sub64)) {
        WasmOperand negative = { .kind = WASM_CONST, .value = -right.value };
        if (wasm_is_small(&negative, work->takes)) {
            TRY(wasm_slot(p, &left, &a));
            return wasm_emit_value(p, work->op == WASM_OP_sub32 ? WASM_OP_add32_i : WASM_OP_add64_i, a, negative.value, work->gives);
        }
    }
    if (right.kind == WASM_CONST && (work->op == WASM_OP_rotr32 || work->op == WASM_OP_rotr64)) {
        TRY(wasm_slot(p, &left, &a));
        return wasm_emit_value(p, work->op == WASM_OP_rotr32 ? WASM_OP_rotl32_i : WASM_OP_rotl64_i, a, -right.value & 63, work->gives);
    }
    TRY(wasm_slot(p, &left, &a));
    TRY(wasm_slot(p, &right, &b));
    return wasm_emit_value(p, work->op, work->swaps ? b : a, work->swaps ? a : b, work->gives);
}

static int wasm_need_memory(WasmParser *p)
{
    return p->head.has_memory ? 0 : wasm_fail(p, "there is no memory");
}

/// Reads the operand of an access: what it is aligned to, at most `most`, and a distance.
static int wasm_read_access(WasmParser *p, uint32_t most, uint32_t *offset)
{
    uint32_t align;

    TRY(wasm_need_memory(p));
    TRY(wasm_read_u32(p, &align));
    if (align > most)
        return wasm_fail(p, "an alignment that is larger than the access");
    return wasm_read_u32(p, offset);
}

/// The slot of an address and the distance from it that has room in a field.
static int wasm_address(WasmParser *p, WasmOperand *address, uint32_t *offset, uint32_t *slot)
{
    if (address->kind == WASM_CONST) {
        address->value += *offset;
        *offset = 0;
        return wasm_slot(p, address, slot);
    }
    TRY(wasm_slot(p, address, slot));
    if (*offset > UINT16_MAX) {
        TRY(wasm_emit(p, wasm_word(WASM_OP_address, *slot, 0, wasm_home(p, address))));
        TRY(wasm_emit(p, *offset));
        *slot = wasm_home(p, address);
        *offset = 0;
    }
    return 0;
}

typedef struct WasmAccess {
    uint16_t op;
    uint8_t type;
    uint8_t align;
} WasmAccess;

/// The instructions 0x28 to 0x3e.
static const WasmAccess wasm_accesses[] = {
    { WASM_OP_load32, WASM_I32, 2 }, { WASM_OP_load64, WASM_I64, 3 }, { WASM_OP_load32, WASM_F32, 2 }, { WASM_OP_load64, WASM_F64, 3 },
    { WASM_OP_load8_s32, WASM_I32, 0 }, { WASM_OP_load8_u, WASM_I32, 0 }, { WASM_OP_load16_s32, WASM_I32, 1 }, { WASM_OP_load16_u, WASM_I32, 1 },
    { WASM_OP_load8_s64, WASM_I64, 0 }, { WASM_OP_load8_u, WASM_I64, 0 }, { WASM_OP_load16_s64, WASM_I64, 1 }, { WASM_OP_load16_u, WASM_I64, 1 },
    { WASM_OP_load32_s64, WASM_I64, 2 }, { WASM_OP_load32, WASM_I64, 2 },
    { WASM_OP_store32, WASM_I32, 2 }, { WASM_OP_store64, WASM_I64, 3 }, { WASM_OP_store32, WASM_F32, 2 }, { WASM_OP_store64, WASM_F64, 3 },
    { WASM_OP_store8, WASM_I32, 0 }, { WASM_OP_store16, WASM_I32, 1 }, { WASM_OP_store8, WASM_I64, 0 }, { WASM_OP_store16, WASM_I64, 1 },
    { WASM_OP_store32, WASM_I64, 2 },
};
_Static_assert(countof(wasm_accesses) == 0x3e - 0x28 + 1, "one row for each instruction");

static int wasm_access(WasmParser *p, uint8_t instruction)
{
    const WasmAccess *access = &wasm_accesses[instruction - 0x28];
    WasmOperand address, value;
    uint32_t offset, slot, from;

    TRY(wasm_read_access(p, access->align, &offset));
    if (instruction < 0x36) {
        TRY(wasm_pop(p, WASM_I32, &address));
        TRY(wasm_address(p, &address, &offset, &slot));
        return wasm_emit_value(p, access->op, slot, offset, access->type);
    }
    TRY(wasm_pop(p, access->type, &value));
    TRY(wasm_pop(p, WASM_I32, &address));
    TRY(wasm_slot(p, &value, &from));
    TRY(wasm_address(p, &address, &offset, &slot));
    return wasm_emit(p, wasm_word(access->op, slot, from, offset));
}

/// One of the works in wasm_run.h: operands side by side, and at most one result in the place of the first.
static int wasm_emit_work(WasmParser *p, WasmWork work, const uint8_t *types, uint32_t count, uint8_t gives, uint32_t b, uint64_t x)
{
    uint32_t slot;

    TRY(wasm_pop_all(p, types, count, &slot));
    TRY(wasm_emit(p, wasm_word(WASM_OP_work, slot, b, work)));
    TRY(wasm_emit(p, x));
    return gives ? wasm_push(p, gives) : 0;
}
#define WASM_TYPES(...) (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ })

static int wasm_read_table(WasmParser *p, uint32_t *index, uint8_t *type)
{
    TRY(wasm_read_u32(p, index));
    if (*index >= p->tables.count)
        return wasm_fail(p, "a table that does not exist");
    *type = WASM_ITEMS(p, tables, WasmTableDef)[*index].type;
    return 0;
}

static int wasm_read_segment(WasmParser *p, uint32_t *index)
{
    TRY(wasm_read_u32(p, index));
    if (!p->has_data_count)
        return wasm_fail(p, "the section with the number of data segments is missing");
    return *index < p->data_count ? 0 : wasm_fail(p, "a data segment that does not exist");
}

static int wasm_read_zero(WasmParser *p)
{
    uint8_t zero;

    TRY(wasm_read_byte(p, &zero));
    return zero ? wasm_fail(p, "more than one memory is not supported") : 0;
}

/// The instructions behind 0xfc.
static int wasm_long_instruction(WasmParser *p)
{
    uint32_t instruction, index, other;
    uint8_t type, other_type;

    TRY(wasm_read_u32(p, &instruction));
    if (instruction < countof(wasm_saturating))
        return wasm_numeric(p, &wasm_saturating[instruction]);
    switch (instruction) {
    case 8:
        TRY(wasm_read_segment(p, &index));
        TRY(wasm_read_zero(p));
        TRY(wasm_need_memory(p));
        return wasm_emit_work(p, WASM_WORK_memory_init, WASM_TYPES(WASM_I32, WASM_I32, WASM_I32), 0, 0, index);
    case 9:
        TRY(wasm_read_segment(p, &index));
        return wasm_emit_work(p, WASM_WORK_data_drop, NULL, 0, 0, 0, index);
    case 10:
        TRY(wasm_read_zero(p));
        TRY(wasm_read_zero(p));
        TRY(wasm_need_memory(p));
        return wasm_emit_work(p, WASM_WORK_memory_copy, WASM_TYPES(WASM_I32, WASM_I32, WASM_I32), 0, 0, 0);
    case 11:
        TRY(wasm_read_zero(p));
        TRY(wasm_need_memory(p));
        return wasm_emit_work(p, WASM_WORK_memory_fill, WASM_TYPES(WASM_I32, WASM_I32, WASM_I32), 0, 0, 0);
    case 12:
    case 13:
        TRY(wasm_read_u32(p, &other));
        if (other >= p->elements.count)
            return wasm_fail(p, "an element segment that does not exist");
        if (instruction == 13)
            return wasm_emit_work(p, WASM_WORK_elem_drop, NULL, 0, 0, 0, other);
        TRY(wasm_read_table(p, &index, &type));
        if (WASM_ITEMS(p, elements, WasmElements)[other].type != type)
            return wasm_fail(p, "a table and a segment of different types");
        return wasm_emit_work(p, WASM_WORK_table_init, WASM_TYPES(WASM_I32, WASM_I32, WASM_I32), 0, index, other);
    case 14:
        TRY(wasm_read_table(p, &index, &type));
        TRY(wasm_read_table(p, &other, &other_type));
        if (type != other_type)
            return wasm_fail(p, "two tables of different types");
        return wasm_emit_work(p, WASM_WORK_table_copy, WASM_TYPES(WASM_I32, WASM_I32, WASM_I32), 0, index, other);
    case 15:
        TRY(wasm_read_table(p, &index, &type));
        return wasm_emit_work(p, WASM_WORK_table_grow, WASM_TYPES(type, WASM_I32), WASM_I32, index, 0);
    case 16:
        TRY(wasm_read_table(p, &index, &type));
        return wasm_emit_work(p, WASM_WORK_table_size, NULL, 0, WASM_I32, index, 0);
    case 17:
        TRY(wasm_read_table(p, &index, &type));
        return wasm_emit_work(p, WASM_WORK_table_fill, WASM_TYPES(WASM_I32, type, WASM_I32), 0, index, 0);
    }
    return wasm_fail(p, "an instruction that does not exist");
}

static int wasm_call_instruction(WasmParser *p, bool is_indirect)
{
    const WasmFuncType *type;
    WasmOperand index;
    uint32_t function = 0, type_index = 0, table = 0, slot, index_slot = 0;
    uint8_t table_type;

    if (is_indirect) {
        TRY(wasm_read_u32(p, &type_index));
        if (type_index >= p->type_map.count)
            return wasm_fail(p, "a type that does not exist");
        type_index = WASM_ITEMS(p, type_map, uint32_t)[type_index];
        TRY(wasm_read_table(p, &table, &table_type));
        if (table_type != WASM_FUNCREF)
            return wasm_fail(p, "a call through a table without functions");
        TRY(wasm_pop(p, WASM_I32, &index));
        if (!p->is_dead)
            TRY(wasm_slot(p, &index, &index_slot));
    } else {
        TRY(wasm_read_function(p, &function));
        type_index = WASM_ITEMS(p, funcs, WasmFuncDef)[function].type;
    }
    type = &WASM_ITEMS(p, types, WasmFuncType)[type_index];
    TRY(wasm_pop_all(p, WASM_ITEMS(p, type_bytes, uint8_t) + type->at, type->params, &slot));
    if (is_indirect) {
        TRY(wasm_emit(p, wasm_word(WASM_OP_call_indirect, slot, index_slot, table)));
        TRY(wasm_emit(p, type_index));
    } else {
        TRY(wasm_emit(p, wasm_word_n(function < p->head.imported_funcs ? WASM_OP_call_link : WASM_OP_call, slot, function)));
    }
    return wasm_push_all(p, WASM_ITEMS(p, type_bytes, uint8_t) + type->at + type->params, type->results);
}

static int wasm_select(WasmParser *p, uint8_t type)
{
    WasmOperand condition, left, right;
    uint32_t a, b, c;

    TRY(wasm_pop(p, WASM_I32, &condition));
    TRY(wasm_pop(p, type, &right));
    TRY(wasm_pop(p, type ? type : right.type, &left));
    if (!type) {
        type = right.type ? right.type : left.type;
        if (wasm_is_reference(type) || wasm_is_reference(left.type))
            return wasm_fail(p, "a select of references needs a type");
    }
    TRY(wasm_slot(p, &left, &a));
    TRY(wasm_slot(p, &right, &b));
    TRY(wasm_slot(p, &condition, &c));
    TRY(wasm_emit_value(p, type == WASM_V128 ? WASM_OP_select128 : WASM_OP_select, a, b, type));
    TRY(wasm_emit(p, c));
    p->last = p->is_dead ? WASM_NONE : p->code.count - 2;
    p->last_shift = 48;
    return 0;
}

static int wasm_global_instruction(WasmParser *p, bool writes)
{
    const WasmGlobalDef *global;
    WasmOperand value;
    uint32_t index, slot;

    TRY(wasm_read_u32(p, &index));
    if (index >= p->globals.count)
        return wasm_fail(p, "a global that does not exist");
    global = &WASM_ITEMS(p, globals, WasmGlobalDef)[index];
    if (writes && !global->is_mutable)
        return wasm_fail(p, "a global that cannot be written");
    if (wasm_is_reference(global->type)) {
        if (writes)
            return wasm_emit_work(p, WASM_WORK_ref_set, WASM_TYPES(global->type), 0, 0, index);
        return wasm_emit_work(p, WASM_WORK_ref_get, NULL, 0, global->type, 0, index);
    }
    if (!writes)
        return wasm_emit_value_n(p, global->type == WASM_V128 ? WASM_OP_cell_get128 : global->cell ? WASM_OP_cell_get : WASM_OP_global_get, index, global->type);
    TRY(wasm_pop(p, global->type, &value));
    TRY(wasm_slot(p, &value, &slot));
    return wasm_emit(p, wasm_word_n(global->type == WASM_V128 ? WASM_OP_cell_set128 : global->cell ? WASM_OP_cell_set : WASM_OP_global_set, slot, index));
}

typedef enum WasmVectorKind {
    WASM_V_NONE,
    WASM_V_LOAD,
    WASM_V_STORE,
    WASM_V_CONSTANT,
    WASM_V_SHUFFLE,
    WASM_V_SPLAT,
    WASM_V_EXTRACT,
    WASM_V_REPLACE,
    WASM_V_LOAD_LANE,
    WASM_V_STORE_LANE,
    WASM_V_ONE,
    WASM_V_TWO,
    WASM_V_SWAPPED,
    WASM_V_THREE,
    WASM_V_SHIFT,
    WASM_V_TEST,
} WasmVectorKind;

/// `lanes` is the number of lanes, or what an access is aligned to at most.
typedef struct WasmVectorRow {
    uint16_t op;
    uint8_t kind;
    uint8_t type;
    uint8_t lanes;
} WasmVectorRow;

static const WasmVectorRow wasm_vector_rows[256] = {
#define X(number, name, kind, type, lanes) [number] = { WASM_OP_v_##name, WASM_V_##kind, type, lanes },
    WASM_VECTORS(X)
    WASM_VECTORS_AGAIN(X)
#undef X
};

static int wasm_read_lane(WasmParser *p, uint32_t lanes, uint8_t *lane)
{
    TRY(wasm_read_byte(p, lane));
    return *lane < lanes ? 0 : wasm_fail(p, "a lane that does not exist");
}

/// Pops `count` vectors and gives their slots.
static int wasm_pop_vectors(WasmParser *p, uint32_t count, uint32_t *slots)
{
    WasmOperand operands[3];

    for (uint32_t i = count; i-- > 0;)
        TRY(wasm_pop(p, WASM_V128, &operands[i]));
    for (uint32_t i = 0; i < count; i++)
        TRY(wasm_slot(p, &operands[i], &slots[i]));
    return 0;
}

/// An operation that gives a value and has one more word.
static int wasm_emit_value_and(WasmParser *p, uint32_t op, uint32_t a, uint32_t b, uint8_t type, uint64_t more)
{
    uint32_t made;

    TRY(wasm_emit_value(p, op, a, b, type));
    made = p->last;
    TRY(wasm_emit(p, more));
    p->last = made;
    return 0;
}

/// The instructions behind 0xfd.
static int wasm_vector_instruction(WasmParser *p)
{
    WasmOperand address, value;
    WasmVectorRow row;
    uint32_t instruction, offset, slot, slots[3];
    uint64_t low, high;
    uint8_t lane;

    TRY(wasm_read_u32(p, &instruction));
    if (instruction >= countof(wasm_vector_rows))
        return wasm_fail(p, "relaxed SIMD is not supported");
    row = wasm_vector_rows[instruction];
    switch (row.kind) {
    case WASM_V_LOAD:
        TRY(wasm_read_access(p, row.lanes, &offset));
        TRY(wasm_pop(p, WASM_I32, &address));
        TRY(wasm_address(p, &address, &offset, &slot));
        return wasm_emit_value(p, row.op, slot, offset, WASM_V128);
    case WASM_V_STORE:
        TRY(wasm_read_access(p, row.lanes, &offset));
        TRY(wasm_pop_vectors(p, 1, slots));
        TRY(wasm_pop(p, WASM_I32, &address));
        TRY(wasm_address(p, &address, &offset, &slot));
        return wasm_emit(p, wasm_word(row.op, slot, slots[0], offset));
    case WASM_V_CONSTANT:
        TRY(wasm_read_fixed(p, 8, &low));
        TRY(wasm_read_fixed(p, 8, &high));
        TRY(wasm_emit_value_n(p, row.op, 0, WASM_V128));
        slot = p->last;
        TRY(wasm_emit(p, low));
        TRY(wasm_emit(p, high));
        p->last = slot;
        return 0;
    case WASM_V_SHUFFLE:
        for (int i = 0; i < 16; i++) {
            TRY(wasm_read_lane(p, 32, &lane));
            if (i < 8)
                low = (i ? low : 0) | (uint64_t)lane << 8 * i;
            else
                high = (i > 8 ? high : 0) | (uint64_t)lane << 8 * (i - 8);
        }
        TRY(wasm_pop_vectors(p, 2, slots));
        TRY(wasm_emit_value(p, row.op, slots[0], slots[1], WASM_V128));
        slot = p->last;
        TRY(wasm_emit(p, low));
        TRY(wasm_emit(p, high));
        p->last = slot;
        return 0;
    case WASM_V_SPLAT:
        TRY(wasm_pop(p, row.type, &value));
        TRY(wasm_slot(p, &value, &slot));
        return wasm_emit_value(p, row.op, slot, 0, WASM_V128);
    case WASM_V_EXTRACT:
        TRY(wasm_read_lane(p, row.lanes, &lane));
        TRY(wasm_pop_vectors(p, 1, slots));
        return wasm_emit_value(p, row.op, slots[0], lane, row.type);
    case WASM_V_REPLACE:
        TRY(wasm_read_lane(p, row.lanes, &lane));
        TRY(wasm_pop(p, row.type, &value));
        TRY(wasm_slot(p, &value, &slot));
        TRY(wasm_pop_vectors(p, 1, slots));
        return wasm_emit_value_and(p, row.op, slot, slots[0], WASM_V128, lane);
    case WASM_V_LOAD_LANE:
        TRY(wasm_read_access(p, row.lanes, &offset));
        TRY(wasm_read_lane(p, 16 >> row.lanes, &lane));
        TRY(wasm_pop_vectors(p, 1, slots));
        TRY(wasm_pop(p, WASM_I32, &address));
        TRY(wasm_slot(p, &address, &slot));
        return wasm_emit_value_and(p, row.op, slot, slots[0], WASM_V128, (uint64_t)offset << 8 | lane);
    case WASM_V_STORE_LANE:
        TRY(wasm_read_access(p, row.lanes, &offset));
        TRY(wasm_read_lane(p, 16 >> row.lanes, &lane));
        TRY(wasm_pop_vectors(p, 1, slots));
        TRY(wasm_pop(p, WASM_I32, &address));
        TRY(wasm_address(p, &address, &offset, &slot));
        TRY(wasm_emit(p, wasm_word(row.op, slot, slots[0], offset)));
        return wasm_emit(p, lane);
    case WASM_V_ONE:
        TRY(wasm_pop_vectors(p, 1, slots));
        return wasm_emit_value(p, row.op, slots[0], 0, WASM_V128);
    case WASM_V_TWO:
        TRY(wasm_pop_vectors(p, 2, slots));
        return wasm_emit_value(p, row.op, slots[0], slots[1], WASM_V128);
    case WASM_V_SWAPPED:
        TRY(wasm_pop_vectors(p, 2, slots));
        return wasm_emit_value(p, row.op, slots[1], slots[0], WASM_V128);
    case WASM_V_THREE:
        TRY(wasm_pop_vectors(p, 3, slots));
        return wasm_emit_value_and(p, row.op, slots[0], slots[1], WASM_V128, slots[2]);
    case WASM_V_SHIFT:
        TRY(wasm_pop(p, WASM_I32, &value));
        TRY(wasm_slot(p, &value, &slot));
        TRY(wasm_pop_vectors(p, 1, slots));
        return wasm_emit_value(p, row.op, slots[0], slot, WASM_V128);
    case WASM_V_TEST:
        TRY(wasm_pop_vectors(p, 1, slots));
        return wasm_emit_value(p, row.op, slots[0], 0, WASM_I32);
    }
    return wasm_fail(p, "an instruction that does not exist");
}

static int wasm_instruction(WasmParser *p)
{
    WasmBlock *block;
    WasmOperand operand;
    uint8_t instruction, type;
    uint32_t index, slot, count;
    uint64_t bits;
    int64_t number;

    TRY(wasm_work(p, 1));
    TRY(wasm_read_byte(p, &instruction));
    if (instruction >= 0x45 && instruction <= 0xc4)
        return wasm_numeric(p, &wasm_numerics[instruction - 0x45]);
    if (instruction >= 0x28 && instruction <= 0x3e)
        return wasm_access(p, instruction);
    switch (instruction) {
    case 0x00:
        TRY(wasm_emit(p, WASM_OP_unreachable));
        wasm_bury(p);
        return 0;
    case 0x01:
        return 0;
    case 0x02:
        return wasm_begin_block(p, WASM_BLOCK);
    case 0x03:
        return wasm_begin_block(p, WASM_LOOP);
    case 0x04:
        return wasm_begin_block(p, WASM_IF);
    case 0x05:
        return wasm_begin_else(p);
    case 0x0b:
        return wasm_end_block(p);
    case 0x0c: {
        const uint8_t *types;
        TRY(wasm_read_label(p, &block));
        types = wasm_label(block, &count);
        TRY(wasm_check_top(p, types, count));
        TRY(wasm_settle_values(p, count));
        TRY(wasm_emit_jump(p, block));
        wasm_bury(p);
        return 0;
    }
    case 0x0d:
        return wasm_branch_if(p);
    case 0x0e:
        return wasm_branch_table(p);
    case 0x0f:
        block = wasm_block(p, p->blocks.count - 1);
        TRY(wasm_check_top(p, block->results, block->result_count));
        TRY(wasm_emit_return(p));
        wasm_bury(p);
        return 0;
    case 0x10:
        return wasm_call_instruction(p, false);
    case 0x11:
        return wasm_call_instruction(p, true);
    case 0x1a:
        return wasm_pop(p, WASM_ANY, &operand);
    case 0x1b:
        return wasm_select(p, WASM_ANY);
    case 0x1c:
        TRY(wasm_read_u32(p, &count));
        if (count != 1)
            return wasm_fail(p, "a select with other than one type");
        TRY(wasm_read_type(p, &type));
        return wasm_select(p, type);
    case 0x20:
        TRY(wasm_read_local(p, &index));
        return wasm_push_operand(p, WASM_ITEMS(p, locals, uint8_t)[index], WASM_LOCAL, WASM_ITEMS(p, places, uint32_t)[index]);
    case 0x21:
    case 0x22:
        TRY(wasm_read_local(p, &index));
        return wasm_write_local(p, index, instruction == 0x22);
    case 0x23:
    case 0x24:
        return wasm_global_instruction(p, instruction == 0x24);
    case 0x25:
        TRY(wasm_read_table(p, &index, &type));
        return wasm_emit_work(p, WASM_WORK_table_get, WASM_TYPES(WASM_I32), type, index, 0);
    case 0x26:
        TRY(wasm_read_table(p, &index, &type));
        return wasm_emit_work(p, WASM_WORK_table_set, WASM_TYPES(WASM_I32, type), 0, index, 0);
    case 0x3f:
        TRY(wasm_read_zero(p));
        TRY(wasm_need_memory(p));
        return wasm_emit_value_n(p, WASM_OP_memory_size, 0, WASM_I32);
    case 0x40:
        TRY(wasm_read_zero(p));
        TRY(wasm_need_memory(p));
        return wasm_emit_work(p, WASM_WORK_memory_grow, WASM_TYPES(WASM_I32), WASM_I32, 0, 0);
    case 0x41:
        TRY(wasm_read_signed(p, 32, &number));
        return wasm_push_operand(p, WASM_I32, WASM_CONST, (uint32_t)number);
    case 0x42:
        TRY(wasm_read_signed(p, 64, &number));
        return wasm_push_operand(p, WASM_I64, WASM_CONST, number);
    case 0x43:
        TRY(wasm_read_fixed(p, 4, &bits));
        return wasm_push_operand(p, WASM_F32, WASM_CONST, bits);
    case 0x44:
        TRY(wasm_read_fixed(p, 8, &bits));
        return wasm_push_operand(p, WASM_F64, WASM_CONST, bits);
    case 0xd0:
        TRY(wasm_read_reference_type(p, &type));
        return wasm_push_operand(p, type, WASM_CONST, 0);
    case 0xd1:
        TRY(wasm_pop(p, WASM_ANY, &operand));
        if (operand.type != WASM_ANY && !wasm_is_reference(operand.type))
            return wasm_fail(p, "expected a reference");
        TRY(wasm_slot(p, &operand, &slot));
        return wasm_emit_value(p, WASM_OP_eqz64, slot, 0, WASM_I32);
    case 0xd2:
        TRY(wasm_read_function(p, &index));
        if (WASM_ITEMS(p, funcs, WasmFuncDef)[index].ref == WASM_NONE)
            return wasm_fail(p, "a reference to a function that is not declared");
        wasm_refer(p, index, true);
        return wasm_emit_work(p, WASM_WORK_ref_func, NULL, 0, WASM_FUNCREF, 0, index);
    case 0xfc:
        return wasm_long_instruction(p);
    case 0xfd:
        return wasm_vector_instruction(p);
    }
    p->at--;
    return wasm_fail(p, instruction == 0xfe ? "threads are not supported" : "an instruction that is not supported");
}

/// The body of one function. A function with a jump that is too far for a field of 16 bits is read a second time, without comparisons
/// that jump.
static int wasm_read_body(WasmParser *p, uint32_t function)
{
    const uint8_t *end = p->end, *code, *section_end = p->end;
    const WasmFuncType *type;
    WasmFuncDef *def = &WASM_ITEMS(p, funcs, WasmFuncDef)[function];
    WasmBlock *body;
    uint32_t size, groups, slots = 0, *places = NULL, first = p->code.count;

    TRY(wasm_read_u32(p, &size));
    if (size > WASM_MOST_BODY)
        return wasm_fail(p, "a function that is too large");
    if (size > (size_t)(section_end - p->at))
        return wasm_fail(p, "unexpected end");
    p->end = end = p->at + size;
    p->function = function;
    type = &WASM_ITEMS(p, types, WasmFuncType)[def->type];
    p->locals.count = 0;
    if (type->params) {
        uint8_t *types = wasm_add_items(p, &p->locals, 1, type->params);
        TRY(!types);
        memcpy(types, WASM_ITEMS(p, type_bytes, uint8_t) + type->at, type->params);
    }
    TRY(wasm_read_count(p, UINT32_MAX, &groups));
    while (groups--) {
        uint32_t count;
        uint8_t local_type, *types;
        TRY(wasm_read_u32(p, &count));
        if (count > WASM_MOST_LOCALS || p->locals.count + count > WASM_MOST_LOCALS)
            return wasm_fail(p, "too many variables");
        TRY(wasm_read_type(p, &local_type));
        if (!count)
            continue;
        types = wasm_add_items(p, &p->locals, 1, count);
        TRY(!types);
        memset(types, local_type, count);
    }
    p->places.count = 0;
    if (p->locals.count) {
        places = wasm_add_items(p, &p->places, sizeof(uint32_t), p->locals.count);
        TRY(!places);
    }
    for (uint32_t i = 0; i < p->locals.count; i++) {
        places[i] = slots;
        slots += wasm_width(WASM_ITEMS(p, locals, uint8_t)[i]);
    }
    if (slots + WASM_RECORD > UINT16_MAX)
        return wasm_fail(p, "a function with too many variables and operands");
    code = p->at;
    p->no_fusion = false;
again:
    p->at = code;
    p->base = slots + WASM_RECORD;
    p->height = p->top = p->highest = p->settled = 0;
    p->last = WASM_NONE;
    p->is_dead = p->too_far = false;
    p->patches.count = p->blocks.count = 0;
    p->stubs = 0;
    body = WASM_ADD(p, blocks, WasmBlock);
    TRY(!body);
    *body = (WasmBlock){ .kind = WASM_BODY, .results = WASM_ITEMS(p, type_bytes, uint8_t) + type->at + type->params, .result_count = type->results };
    p->in_function = true;
    while (p->blocks.count) {
        if (p->at >= end)
            return wasm_fail(p, "a function without an end");
        TRY(wasm_instruction(p));
    }
    if (p->at != end)
        return wasm_fail(p, "bytes behind the end of a function");
    if (p->too_far) {
        p->code.count = first;
        p->no_fusion = true;
        goto again;
    }
    if (p->code.count - first > WASM_MOST_WORDS(size))
        return wasm_fail(p, "a function whose code grows too much");
    p->in_function = false;
    def->start = first;
    def->locals = slots;
    def->frame = max_uint32(p->base + p->highest, def->results);
    p->end = section_end;
    return 0;
}

/// Equal types get one number, so that a call through a table compares numbers.
static int wasm_read_types(WasmParser *p, uint32_t count, uint32_t *table, uint32_t mask)
{
    for (uint32_t i = 0; i < count; i++) {
        uint32_t at = p->type_bytes.count, params, results, place, *mapped;
        uint8_t form, *bytes;
        bool gives_func = false, has_vector = false;
        TRY(wasm_read_byte(p, &form));
        if (form != 0x60) {
            p->at--;
            return wasm_fail(p, "a type that is not supported");
        }
        TRY(wasm_read_count(p, WASM_MOST_PARAMS, &params));
        for (uint32_t j = 0; j < params; j++) {
            bytes = WASM_ADD(p, type_bytes, uint8_t);
            TRY(!bytes || wasm_read_type(p, bytes));
            has_vector |= *bytes == WASM_V128;
        }
        TRY(wasm_read_count(p, WASM_MOST_PARAMS, &results));
        for (uint32_t j = 0; j < results; j++) {
            bytes = WASM_ADD(p, type_bytes, uint8_t);
            TRY(!bytes || wasm_read_type(p, bytes));
            gives_func |= *bytes == WASM_FUNCREF;
            has_vector |= *bytes == WASM_V128;
        }
        bytes = WASM_ITEMS(p, type_bytes, uint8_t);
        for (place = wyhash(p->ctx->rt->hash_key, params, bytes + at, params + results) & mask; table[place]; place = (place + 1) & mask) {
            const WasmFuncType *other = &WASM_ITEMS(p, types, WasmFuncType)[table[place] - 1];
            if (other->params == params && other->results == results && !memcmp(bytes + other->at, bytes + at, params + results))
                break;
        }
        if (table[place]) {
            p->type_bytes.count = at;
        } else {
            WasmFuncType *type = WASM_ADD(p, types, WasmFuncType);
            TRY(!type);
            *type = (WasmFuncType){ .at = at, .params = params, .results = results, .gives_func = gives_func, .has_vector = has_vector };
            table[place] = p->types.count;
        }
        mapped = WASM_ADD(p, type_map, uint32_t);
        TRY(!mapped);
        *mapped = table[place] - 1;
    }
    return 0;
}

static int wasm_type_section(WasmParser *p)
{
    uint32_t count, room = 16;
    uint32_t *table;
    int status;

    TRY(wasm_read_count(p, WASM_MOST_ITEMS, &count));
    if (!count)
        return 0;
    while (room < count * 2)
        room *= 2;
    table = js_calloc_rt(p->ctx->rt, room, sizeof(*table));
    if (!table) {
        p->no_memory = true;
        return wasm_fail(p, "out of memory");
    }
    status = wasm_read_types(p, count, table, room - 1);
    js_free_rt(p->ctx->rt, table);
    return status;
}

static int wasm_add_function(WasmParser *p)
{
    uint32_t index;
    const WasmFuncType *type;
    WasmFuncDef *def;

    TRY(wasm_read_u32(p, &index));
    if (index >= p->type_map.count)
        return wasm_fail(p, "a type that does not exist");
    if (p->funcs.count == WASM_MOST_ITEMS)
        return wasm_fail(p, "too many functions");
    index = WASM_ITEMS(p, type_map, uint32_t)[index];
    type = &WASM_ITEMS(p, types, WasmFuncType)[index];
    def = WASM_ADD(p, funcs, WasmFuncDef);
    TRY(!def);
    *def = (WasmFuncDef){ .start = WASM_NONE, .type = index, .ref = WASM_NONE };
    def->params = wasm_width_of(WASM_ITEMS(p, type_bytes, uint8_t) + type->at, type->params);
    def->results = wasm_width_of(WASM_ITEMS(p, type_bytes, uint8_t) + type->at + type->params, type->results);
    def->frame = max_uint32(def->params, def->results);
    return 0;
}

static int wasm_add_table(WasmParser *p)
{
    WasmTableDef *table;

    if (p->tables.count == UINT16_MAX)
        return wasm_fail(p, "too many tables");
    table = WASM_ADD(p, tables, WasmTableDef);
    TRY(!table);
    TRY(wasm_read_reference_type(p, &table->type));
    return wasm_read_limits(p, &table->limits, UINT32_MAX, "a table that is too large");
}

static int wasm_add_memory(WasmParser *p)
{
    if (p->head.has_memory)
        return wasm_fail(p, "more than one memory is not supported");
    p->head.has_memory = true;
    return wasm_read_limits(p, &p->head.memory, WASM_MOST_DECLARED_PAGES, "a memory that is too large");
}

static int wasm_read_global_type(WasmParser *p, WasmGlobalDef *global)
{
    uint8_t is_mutable;

    TRY(wasm_read_type(p, &global->type));
    TRY(wasm_read_byte(p, &is_mutable));
    if (is_mutable > 1)
        return wasm_fail(p, "a global that is neither constant nor mutable");
    global->is_mutable = is_mutable;
    global->cell = wasm_is_reference(global->type) || global->type == WASM_V128;
    return 0;
}

static int wasm_import_section(WasmParser *p)
{
    uint32_t count;

    TRY(wasm_read_count(p, WASM_MOST_ITEMS, &count));
    while (count--) {
        WasmImport *import = WASM_ADD(p, imports, WasmImport);
        TRY(!import);
        import->is_constant = false;
        TRY(wasm_read_name(p, &import->module));
        TRY(wasm_read_name(p, &import->name));
        TRY(wasm_read_byte(p, &import->kind));
        switch (import->kind) {
        case WASM_FUNC:
            import->index = p->funcs.count;
            TRY(wasm_add_function(p));
            p->head.imported_funcs++;
            break;
        case WASM_TABLE:
            import->index = p->tables.count;
            TRY(wasm_add_table(p));
            p->head.imported_tables++;
            break;
        case WASM_MEMORY:
            import->index = 0;
            TRY(wasm_add_memory(p));
            break;
        case WASM_GLOBAL: {
            WasmGlobalDef *global = WASM_ADD(p, globals, WasmGlobalDef);
            TRY(!global);
            *global = (WasmGlobalDef){ .init = WASM_NONE };
            import->index = p->globals.count - 1;
            TRY(wasm_read_global_type(p, global));
            global->cell |= global->is_mutable;
            p->head.imported_globals++;
            break;
        }
        default:
            p->at--;
            return wasm_fail(p, "an import of a kind that is not supported");
        }
    }
    return 0;
}

static int wasm_global_section(WasmParser *p)
{
    uint32_t count;

    TRY(wasm_read_count(p, WASM_MOST_ITEMS, &count));
    while (count--) {
        WasmGlobalDef global, *item;
        TRY(wasm_read_global_type(p, &global));
        TRY(wasm_read_constant(p, global.type, &global.init));
        item = WASM_ADD(p, globals, WasmGlobalDef);
        TRY(!item);
        *item = global;
    }
    return 0;
}

/// Whether two exports have one name: they are compared through a table of places, for there may be a million of them.
static int wasm_check_export_names(WasmParser *p)
{
    const WasmExport *exports = WASM_ITEMS(p, exports, WasmExport);
    uint32_t count = p->exports.count, room = 16, *table;
    int status = 0;

    while (room < count * 2)
        room *= 2;
    table = js_calloc_rt(p->ctx->rt, room, sizeof(*table));
    if (!table) {
        p->no_memory = true;
        return wasm_fail(p, "out of memory");
    }
    for (uint32_t i = 0; i < count && !status; i++) {
        const WasmText *name = &exports[i].name;
        status = wasm_work(p, 1 + name->size / 16);
        uint32_t place = wyhash(p->ctx->rt->hash_key, 0, p->start + name->at, name->size) & (room - 1);
        for (; table[place]; place = (place + 1) & (room - 1)) {
            const WasmText *other = &exports[table[place] - 1].name;
            if (other->size == name->size && !memcmp(p->start + other->at, p->start + name->at, name->size)) {
                status = wasm_fail(p, "two exports with the same name");
                break;
            }
        }
        table[place] = i + 1;
    }
    js_free_rt(p->ctx->rt, table);
    return status;
}

static int wasm_export_section(WasmParser *p)
{
    uint32_t count;

    TRY(wasm_read_count(p, WASM_MOST_ITEMS, &count));
    while (count--) {
        WasmExport *export = WASM_ADD(p, exports, WasmExport);
        uint32_t most;
        TRY(!export);
        TRY(wasm_read_name(p, &export->name));
        TRY(wasm_read_byte(p, &export->kind));
        TRY(wasm_read_u32(p, &export->index));
        switch (export->kind) {
        case WASM_FUNC:
            most = p->funcs.count;
            break;
        case WASM_TABLE:
            most = p->tables.count;
            break;
        case WASM_MEMORY:
            most = p->head.has_memory;
            break;
        case WASM_GLOBAL:
            most = p->globals.count;
            break;
        default:
            return wasm_fail(p, "an export of a kind that is not supported");
        }
        if (export->index >= most)
            return wasm_fail(p, "an export of something that does not exist");
        if (export->kind == WASM_FUNC)
            wasm_refer(p, export->index, false);
        if (export->kind == WASM_GLOBAL)
            WASM_ITEMS(p, globals, WasmGlobalDef)[export->index].cell = true;
    }
    return wasm_check_export_names(p);
}

static int wasm_start_section(WasmParser *p)
{
    const WasmFuncDef *def;

    TRY(wasm_read_function(p, &p->head.start));
    def = &WASM_ITEMS(p, funcs, WasmFuncDef)[p->head.start];
    return def->params || def->results ? wasm_fail(p, "a start function with parameters or results") : 0;
}

static int wasm_read_entry(WasmParser *p, const WasmElements *elements, bool is_expression, uint32_t *entry)
{
    uint8_t op, type;

    if (!is_expression) {
        TRY(wasm_read_function(p, entry));
        wasm_refer(p, *entry, true);
        return 0;
    }
    TRY(wasm_read_byte(p, &op));
    switch (op) {
    case 0xd0:
        TRY(wasm_read_reference_type(p, &type));
        *entry = WASM_NONE;
        break;
    case 0xd2:
        TRY(wasm_read_function(p, entry));
        wasm_refer(p, *entry, true);
        type = WASM_FUNCREF;
        break;
    case 0x23: {
        const WasmGlobalDef *global;
        TRY(wasm_read_u32(p, entry));
        if (*entry >= p->globals.count)
            return wasm_fail(p, "a global that does not exist");
        global = &WASM_ITEMS(p, globals, WasmGlobalDef)[*entry];
        if (global->is_mutable)
            return wasm_fail(p, "a constant expression reads a mutable global");
        type = global->type;
        *entry |= WASM_ENTRY_IS_GLOBAL;
        break;
    }
    default:
        p->at--;
        return wasm_fail(p, "an instruction that is not constant");
    }
    if (type != elements->type)
        return wasm_fail(p, "an element of another type");
    TRY(wasm_read_byte(p, &op));
    return op == 0x0b ? 0 : wasm_fail(p, "an element that is no single constant");
}

static int wasm_element_section(WasmParser *p)
{
    uint32_t count;

    TRY(wasm_read_count(p, WASM_MOST_ITEMS, &count));
    while (count--) {
        WasmElements elements = { .type = WASM_FUNCREF, .offset = WASM_NONE }, *item;
        uint32_t flags;
        uint8_t table_type, kind;
        TRY(wasm_read_u32(p, &flags));
        if (flags > 7)
            return wasm_fail(p, "an element segment of a kind that does not exist");
        elements.mode = !(flags & 1) ? WASM_ACTIVE : flags & 2 ? WASM_DECLARED : WASM_PASSIVE;
        if (elements.mode == WASM_ACTIVE) {
            if (flags & 2)
                TRY(wasm_read_u32(p, &elements.table));
            if (elements.table >= p->tables.count)
                return wasm_fail(p, "a table that does not exist");
            TRY(wasm_read_constant(p, WASM_I32, &elements.offset));
        }
        if (flags & 3) {
            if (flags & 4) {
                TRY(wasm_read_reference_type(p, &elements.type));
            } else {
                TRY(wasm_read_byte(p, &kind));
                if (kind)
                    return wasm_fail(p, "elements of a kind that does not exist");
            }
        }
        if (elements.mode == WASM_ACTIVE) {
            table_type = WASM_ITEMS(p, tables, WasmTableDef)[elements.table].type;
            if (table_type != elements.type)
                return wasm_fail(p, "a table and a segment of different types");
        }
        TRY(wasm_read_count(p, WASM_MOST_ENTRIES, &elements.count));
        elements.first = p->entries.count;
        for (uint32_t i = 0; i < elements.count; i++) {
            uint32_t entry, *place;
            TRY(wasm_read_entry(p, &elements, flags & 4, &entry));
            place = WASM_ADD(p, entries, uint32_t);
            TRY(!place);
            *place = entry;
        }
        item = WASM_ADD(p, elements, WasmElements);
        TRY(!item);
        *item = elements;
    }
    return 0;
}

static int wasm_code_section(WasmParser *p)
{
    uint32_t count;

    TRY(wasm_read_count(p, WASM_MOST_ITEMS, &count));
    if (count != p->funcs.count - p->head.imported_funcs)
        return wasm_fail(p, "another number of bodies than of functions");
    while (p->bodies < count)
        TRY(wasm_read_body(p, p->head.imported_funcs + p->bodies++));
    return 0;
}

static int wasm_data_section(WasmParser *p)
{
    uint32_t count;

    TRY(wasm_read_count(p, 100000, &count));
    if (p->has_data_count && count != p->data_count)
        return wasm_fail(p, "another number of data segments than announced");
    while (count--) {
        WasmData data = { .offset = WASM_NONE }, *item;
        uint32_t flags, memory = 0;
        TRY(wasm_read_u32(p, &flags));
        if (flags > 2)
            return wasm_fail(p, "a data segment of a kind that does not exist");
        data.mode = flags == 1 ? WASM_PASSIVE : WASM_ACTIVE;
        if (flags == 2)
            TRY(wasm_read_u32(p, &memory));
        if (data.mode == WASM_ACTIVE) {
            TRY(wasm_need_memory(p));
            if (memory)
                return wasm_fail(p, "more than one memory is not supported");
            TRY(wasm_read_constant(p, WASM_I32, &data.offset));
        }
        TRY(wasm_read_u32(p, &data.bytes.size));
        if (data.bytes.size > (size_t)(p->end - p->at))
            return wasm_fail(p, "unexpected end");
        data.bytes.at = wasm_kept_place(p);
        p->at += data.bytes.size;
        item = WASM_ADD(p, datas, WasmData);
        TRY(!item);
        *item = data;
    }
    return 0;
}

static int wasm_plain_section(WasmParser *p, uint8_t id)
{
    uint32_t count;

    switch (id) {
    case 1:
        return wasm_type_section(p);
    case 2:
        return wasm_import_section(p);
    case 3:
        TRY(wasm_read_count(p, WASM_MOST_ITEMS, &count));
        while (count--)
            TRY(wasm_add_function(p));
        return 0;
    case 4:
        TRY(wasm_read_count(p, UINT16_MAX, &count));
        while (count--)
            TRY(wasm_add_table(p));
        return 0;
    case 5:
        TRY(wasm_read_count(p, 1, &count));
        return count ? wasm_add_memory(p) : 0;
    case 6:
        return wasm_global_section(p);
    case 7:
        return wasm_export_section(p);
    case 8:
        return wasm_start_section(p);
    case 9:
        return wasm_element_section(p);
    case 10:
        return wasm_code_section(p);
    case 11:
        return wasm_data_section(p);
    default:
        p->has_data_count = true;
        return wasm_read_u32(p, &p->data_count);
    }
}

static int wasm_read_module(WasmParser *p)
{
    /// The place of each section in the order of the file. The number of data segments, 12, comes before the code.
    static const uint8_t order[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 10 };
    const uint8_t *end = p->end;
    uint64_t magic, version;
    uint8_t before = 0;

    TRY(!WASM_ADD(p, type_bytes, uint8_t));
    if (end - p->at < 8)
        return wasm_fail(p, "expected a module of at least 8 bytes");
    TRY(wasm_read_fixed(p, 4, &magic));
    if (magic != 0x6d736100) {
        p->at -= 4;
        return wasm_fail(p, "modules begin with '\\0asm'");
    }
    TRY(wasm_read_fixed(p, 4, &version));
    if (version != 1) {
        p->at -= 4;
        return wasm_fail(p, "expected version 1");
    }
    while (p->at < end) {
        uint8_t id;
        uint32_t size;
        p->end = end;
        TRY(wasm_read_byte(p, &id));
        TRY(wasm_read_u32(p, &size));
        if (id >= countof(order)) {
            p->at--;
            return wasm_fail(p, id == 13 ? "exceptions are not supported" : "a section that does not exist");
        }
        if (size > (size_t)(end - p->at))
            return wasm_fail(p, "a section that is longer than the module");
        p->end = p->at + size;
        if (id == 0) {
            WasmCustom *custom = WASM_ADD(p, customs, WasmCustom);
            TRY(!custom);
            TRY(wasm_read_name(p, &custom->name));
            custom->content = (WasmText){ wasm_kept_place(p), p->end - p->at };
            p->at = p->end;
            continue;
        }
        if (order[id] <= before)
            return wasm_fail(p, "a section that is not in its place");
        before = order[id];
        TRY(wasm_plain_section(p, id));
        if (p->at != p->end)
            return wasm_fail(p, "a section that is longer than what is in it");
        if (id == 10) {
            p->removed = size;
            p->code_end = p->at - p->start;
        }
    }
    if (p->bodies != p->funcs.count - p->head.imported_funcs)
        return wasm_fail(p, "functions without a body");
    if (p->has_data_count && p->data_count != p->datas.count)
        return wasm_fail(p, "another number of data segments than announced");
    return 0;
}

/// The bytes of the file but for the contents of the section with the code.
static int wasm_keep_bytes(WasmParser *p, const uint8_t *end)
{
    size_t size = end - p->start - p->removed, before = p->removed ? p->code_end - p->removed : size;
    uint8_t *bytes = wasm_add_items(p, &p->bytes, 1, size);

    TRY(!bytes);
    memcpy(bytes, p->start, before);
    memcpy(bytes + before, p->start + before + p->removed, size - before);
    return 0;
}

static WasmModule *wasm_make_module(WasmParser *p)
{
    WasmModule *module;
    size_t size = (sizeof(WasmModule) + 7) / 8;

#define X(name, type) \
    p->head.name = (WasmList){ size, p->name.count }; \
    size += (p->name.count * sizeof(type) + 7) / 8;
    WASM_LISTS(X)
#undef X
    module = size > UINT32_MAX ? NULL : js_malloc_rt(p->ctx->rt, size * 8);
    if (!module) {
        p->no_memory = true;
        return NULL;
    }
    p->head.uses = 1;
    p->head.size = size * 8;
    *module = p->head;
#define X(name, type) \
    if (p->name.count) \
        memcpy((char *)module + (size_t)module->name.at * 8, p->name.data, p->name.count * sizeof(type));
    WASM_LISTS(X)
#undef X
    return module;
}

/// Compiles a module. NULL with the reason in `error` (at most `room` bytes) if it is wrong. If that is empty there was no memory, or there is the
/// exception of a script that has to stop. The interrupt handler is asked while `bytes` are read, so it must not free them.
static WasmModule *wasm_compile(JSContext *ctx, const uint8_t *bytes, size_t size, char *error, size_t room)
{
    JSRuntime *rt = ctx->rt;
    WasmModule *module = NULL;
    WasmParser *p;

    *error = '\0';
    p = js_mallocz_rt(rt, sizeof(*p));
    if (!p)
        return NULL;
    p->ctx = ctx;
    p->start = p->at = size ? bytes : (const uint8_t *)"";
    p->end = p->start + size;
    p->head.start = WASM_NONE;
    if (size >= 1u << 30) {
        wasm_fail(p, "a module of 1 GiB or more");
    } else if (!wasm_read_module(p)) {
        if (!wasm_keep_bytes(p, p->start + size))
            module = wasm_make_module(p);
    }
    if (!module && !p->no_memory && !p->is_stopped) {
        if (p->in_function)
            snprintf(error, room, "WebAssembly.Module doesn't validate: %s, in function at index %u, at byte %u", p->error, p->function - p->head.imported_funcs, p->error_at);
        else
            snprintf(error, room, "WebAssembly.Module doesn't parse at byte %u: %s", p->error_at, p->error);
    }
    wasm_charge(ctx, p->work, WASM_STEPS);
#define X(name, type) js_free_rt(rt, p->name.data);
    WASM_LISTS(X)
    X(type_map, )
    X(constants, )
    X(operands, )
    X(blocks, )
    X(patches, )
    X(locals, )
    X(places, )
#undef X
    js_free_rt(rt, p);
    return module;
}
#undef TRY
