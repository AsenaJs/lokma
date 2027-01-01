/// The reader of JavaScriptCore's text of Air. See AirReader.h.
#include <stdio.h>
#include <stdlib.h>
#include "AirReader.h"

typedef struct Reader { Arena *arena; AirCode *code; const char *at, *line, *error; } Reader;

typedef struct ReadSpecial { AirSpecial base; const char *name, *line; } ReadSpecial;
static void dumpName(const AirSpecial *s, void (*print)(void *, const char *), void *data) { print(data, ((const ReadSpecial *)s)->name); }
static void dumpLine(const AirSpecial *s, void (*print)(void *, const char *), void *data) { print(data, ((const ReadSpecial *)s)->line); }
_Noreturn static void stop(const AirSpecial *s)
{
    fprintf(stderr, "stand-in: &%s was read from a text, nobody knows its operands\n", ((const ReadSpecial *)s)->name);
    exit(70);
}
static void forEachArg(AirSpecial *s, AirInst *i, AirArgCallback *f, void *data) { (void)i, (void)f, (void)data; stop(s); }
static bool ask(AirSpecial *s, AirInst *i) { (void)i; stop(s); }
static bool askArg(AirSpecial *s, AirInst *i, uint32_t n) { (void)i, (void)n; stop(s); }
static uint32_t askAlias(AirSpecial *s, AirInst *i) { (void)i; stop(s); }
static void report(AirSpecial *s, AirInst *i, const RegisterSet *used) { (void)i, (void)used; stop(s); }
static Jump generate(AirSpecial *s, AirInst *i, MacroAssembler *jit, AirGenerationContext *c) { (void)i, (void)jit, (void)c; stop(s); }
static RegisterSet askRegisters(AirSpecial *s, AirInst *i) { (void)i; stop(s); }
static const AirSpecialType readSpecialType = {
    .name = "read from a text", .forEachArg = forEachArg, .isValid = ask, .admitsStack = askArg, .admitsExtendedOffsetAddr = askArg, .shouldTryAliasingDef = askAlias,
    .reportUsedRegisters = report, .generate = generate, .extraEarlyClobberedRegs = askRegisters, .extraClobberedRegs = askRegisters, .isTerminal = ask, .hasNonArgEffects = ask,
    .hasNonArgNonControlEffects = ask, .dump = dumpName, .deepDump = dumpLine,
};

static void fail(Reader *r, const char *what)
{
    if (!r->error)
        r->error = what;
}

static bool take(Reader *r, const char *text)
{
    if (r->error)
        return false;
    size_t length = strlen(text);
    if (strncmp(r->at, text, length))
        return false;
    r->at += length;
    return true;
}

static void expect(Reader *r, const char *text)
{
    if (!take(r, text))
        fail(r, text);
}

static int64_t takeNumber(Reader *r)
{
    char *end;
    const char *at = r->at;
    int64_t value = !strncmp(at, "0x", 2) ? (int64_t)strtoull(at, &end, 16) : strtoll(at, &end, 10);
    if (end == at)
        fail(r, "a number");
    r->at = end;
    return value;
}

static void endOfLine(Reader *r)
{
    if (r->error)
        return;
    if (*r->at == '\n')
        r->line = ++r->at;
    else if (*r->at)
        fail(r, "the end of the line");
    else
        r->line = r->at;
}

static AirBasicBlock *blockOf(Reader *r)
{
    expect(r, "#");
    int64_t number = takeNumber(r);
    if (r->error || number < 0 || number > 1 << 20) {
        fail(r, "a block with a sensible number");
        return NULL;
    }
    uint32_t index = (uint32_t)number;
    __auto_type blocks = &r->code->blocks;
    if (index >= blocks->size)
        Vector_resize(r->arena, blocks, index + 1);
    if (!blocks->data[index]) {
        AirBasicBlock *block = Arena_allocate(r->arena, sizeof *block);
        block->index = index;
        block->arena = r->arena;
        blocks->data[index] = block;
    }
    return blocks->data[index];
}

static AirFrequentedBlock takeFrequentedBlock(Reader *r)
{
    FrequencyClass frequency = take(r, "Rare:") ? FrequencyClass_Rare : FrequencyClass_Normal;
    return (AirFrequentedBlock){ blockOf(r), frequency };
}

static AirStackSlot *takeSlot(Reader *r)
{
    AirStackSlotKind kind = StackSlotKind_Locked;
    if (take(r, "spill"))
        kind = StackSlotKind_Spill;
    else
        expect(r, "stack");
    int64_t index = takeNumber(r);
    if (index < 0 || index > 1 << 20) {
        fail(r, "a slot with a sensible number");
        return NULL;
    }
    __auto_type slots = &r->code->stackSlots;
    if (index >= slots->size)
        Vector_resize(r->arena, slots, index + 1);
    if (!slots->data[index]) {
        AirStackSlot *slot = Arena_allocate(r->arena, sizeof *slot);
        slot->index = index;
        slot->kind = (uint8_t)kind;
        slots->data[index] = slot;
    }
    if (slots->data[index]->kind != kind)
        fail(r, "a slot of the same kind as before");
    return slots->data[index];
}

static const char *copy(Reader *r, const char *from, size_t length)
{
    char *text = Arena_allocate(r->arena, length + 1);
    memcpy(text, from, length);
    return text;
}

/// "BranchTest64(3,SameAsRep)2": the number behind the last sign that is no digit.
static AirSpecial *takeSpecial(Reader *r)
{
    expect(r, "&");
    const char *begin = r->at, *end = begin;
    for (int depth = 0; *end && *end != '\n' && (depth || (*end != ',' && *end != ':')); end++)
        depth += *end == '(' ? 1 : *end == ')' ? -1 : 0;
    const char *digits = end;
    while (digits > begin && digits[-1] >= '0' && digits[-1] <= '9')
        digits--;
    if (digits == end || digits == begin) {
        fail(r, "a special with a number");
        return NULL;
    }
    r->at = end;
    unsigned long index = strtoul(digits, NULL, 10);
    if (index > 1 << 20) {
        fail(r, "a special with a sensible number");
        return NULL;
    }
    __auto_type specials = &r->code->specials;
    if (index >= specials->size)
        Vector_resize(r->arena, specials, index + 1);
    if (!specials->data[index]) {
        ReadSpecial *special = Arena_allocate(r->arena, sizeof *special);
        special->base = (AirSpecial){ &readSpecialType, r->code, index };
        special->name = copy(r, begin, (size_t)(digits - begin));
        special->line = "";
        specials->data[index] = &special->base;
    }
    return specials->data[index];
}

static AirTmp takeTmp(Reader *r)
{
    static const struct { const char *name; bool isFP; } names[] = { { "%tmp", false }, { "%ftmp", true } };
    for (int i = 0; i < 2; i++) {
        if (!take(r, names[i].name))
            continue;
        int64_t index = takeNumber(r);
        uint32_t *count = names[i].isFP ? &r->code->numFPTmps : &r->code->numGPTmps;
        if (index < 0 || index > 1 << 24) {
            fail(r, "a name with a sensible number");
            return 0;
        }
        if (index >= *count)
            *count = index + 1;
        return names[i].isFP ? AirTmp_fpTmpForIndex(index) : AirTmp_gpTmpForIndex(index);
    }
    size_t length = *r->at == '%' ? 1 : 0;
    while (length && ((r->at[length] >= 'a' && r->at[length] <= 'z') || (r->at[length] >= '0' && r->at[length] <= '9')))
        length++;
#if defined(__x86_64__) || defined(_M_X64)
    static const char *const registers[] = { "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15" };
    static const char fraction[] = "xmm";
#else
    static const char *const registers[] = { "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x19",
        "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "fp", "lr", "sp" };
    static const char fraction[] = "q";
#endif
    for (uint32_t i = 0; length && i < sizeof registers / sizeof *registers; i++) {
        if (strlen(registers[i]) == length - 1 && !memcmp(registers[i], r->at + 1, length - 1)) {
            r->at += length;
            return AirTmp_fromReg((Reg)i);
        }
    }
    if (!length || strncmp(r->at + 1, fraction, sizeof fraction - 1)) {
        fail(r, "a register");
        return 0;
    }
    r->at += sizeof fraction;
    int64_t index = takeNumber(r);
    if (index < 0 || index >= (int64_t)(sizeof registers / sizeof *registers)) {
        fail(r, "a floating-point register");
        return 0;
    }
    return AirTmp_fromReg((Reg)(firstFPRIndex + index));
}

static bool takeCondition(Reader *r, AirArg *arg)
{
    static const struct { const char *name; AirArg arg; } conditions[] = {
#define RELATION(name) { #name, { .kind = AirArg_RelCond, .condition = name } }
#define RESULT(name) { #name, { .kind = AirArg_ResCond, .condition = name } }
#define DOUBLE(name) { #name, { .kind = AirArg_DoubleCond, .condition = name } }
        RELATION(Equal), RELATION(NotEqual), RELATION(Above), RELATION(AboveOrEqual), RELATION(Below), RELATION(BelowOrEqual), RELATION(GreaterThan), RELATION(GreaterThanOrEqual),
        RELATION(LessThan), RELATION(LessThanOrEqual), RESULT(Carry), RESULT(Overflow), RESULT(Signed), RESULT(PositiveOrZero), RESULT(Zero), RESULT(NonZero),
        DOUBLE(DoubleEqualAndOrdered), DOUBLE(DoubleNotEqualAndOrdered), DOUBLE(DoubleGreaterThanAndOrdered), DOUBLE(DoubleGreaterThanOrEqualAndOrdered), DOUBLE(DoubleLessThanAndOrdered),
        DOUBLE(DoubleLessThanOrEqualAndOrdered), DOUBLE(DoubleEqualOrUnordered), DOUBLE(DoubleNotEqualOrUnordered), DOUBLE(DoubleGreaterThanOrUnordered),
        DOUBLE(DoubleGreaterThanOrEqualOrUnordered), DOUBLE(DoubleLessThanOrUnordered), DOUBLE(DoubleLessThanOrEqualOrUnordered),
        { "Success", { .kind = AirArg_StatusCond, .condition = Success } }, { "Failure", { .kind = AirArg_StatusCond, .condition = Failure } },
#undef RELATION
#undef RESULT
#undef DOUBLE
    };
    size_t length = 0;
    while ((r->at[length] >= 'A' && r->at[length] <= 'Z') || (r->at[length] >= 'a' && r->at[length] <= 'z'))
        length++;
    for (size_t i = 0; i < sizeof conditions / sizeof *conditions; i++) {
        if (strlen(conditions[i].name) == length && !memcmp(conditions[i].name, r->at, length)) {
            r->at += length;
            *arg = conditions[i].arg;
            return true;
        }
    }
    return false;
}

static AirArg takeBraces(Reader *r)
{
    static const char *const lanes[] = { "v128", "i8x16", "i16x8", "i32x4", "i64x2", "f32x4", "f64x2" };
    static const char *const signModes[] = { "None", "Signed", "Unsigned" };
    if (!strncmp(r->at, "0x", 2)) {
        uint32_t word[4];
        for (int i = 0; i < 4; i++) {
            word[i] = (uint32_t)takeNumber(r);
            expect(r, i < 3 ? ", " : " }");
        }
        return AirArg_fpImm128(word[0] | (uint64_t)word[1] << 32, word[2] | (uint64_t)word[3] << 32);
    }
    for (uint8_t lane = 0; lane < 7; lane++) {
        if (!take(r, lanes[lane]))
            continue;
        expect(r, ", SignMode::");
        for (uint8_t mode = 0; mode < 3; mode++) {
            if (take(r, signModes[mode])) {
                expect(r, " }");
                return AirArg_simdInfo(lane, mode);
            }
        }
    }
    fail(r, "a lane");
    return (AirArg){ 0 };
}

static AirArg takeArg(Reader *r)
{
    AirArg arg;
    if (take(r, "<invalid>"))
        return (AirArg){ .kind = AirArg_Invalid };
    if (take(r, "%xzr"))
        return AirArg_zeroReg();
    if (*r->at == '%')
        return AirArg_tmp(takeTmp(r));
    if (take(r, "$")) {
        bool isBig = !strncmp(r->at, "0x", 2);
        int64_t value = takeNumber(r);
        return isBig ? AirArg_bigImm(value) : AirArg_imm(value);
    }
    if (*r->at == '&')
        return AirArg_special(takeSpecial(r));
    if (take(r, "{ "))
        return takeBraces(r);
    if (takeCondition(r, &arg))
        return arg;
    int64_t number = *r->at == '(' ? 0 : takeNumber(r);
    if (!take(r, "(")) {
        if (number < 8 || number > 128 || number & (number - 1)) {
            fail(r, "a width");
            return (AirArg){ 0 };
        }
        return AirArg_widthArg((Width)(__builtin_ctzll((uint64_t)number) - 3));
    }
    int32_t offset = (int32_t)number;
    if (take(r, "callArg)"))
        return AirArg_callArg(offset);
    if (*r->at == 's') {
        arg = AirArg_stack(takeSlot(r), offset);
        expect(r, ")");
        return arg;
    }
    AirTmp base = takeTmp(r);
    if (take(r, ")"))
        return AirArg_addr(base, offset);
    expect(r, ",");
    bool isPre = take(r, "Pre($");
    if (isPre || take(r, "Post($")) {
        offset = (int32_t)takeNumber(r);
        expect(r, "))");
        return isPre ? AirArg_preIndex(base, offset) : AirArg_postIndex(base, offset);
    }
    AirTmp index = takeTmp(r);
    AirArgExtend extend = take(r, ",ZExt32") ? AirArgExtend_ZExt32 : take(r, ",SExt32") ? AirArgExtend_SExt32 : AirArgExtend_None;
    int scale = take(r, ",") ? __builtin_ctzll((uint64_t)takeNumber(r) | 1 << 4) : 0;
    expect(r, ")");
    return AirArg_index(base, index, scale, offset, extend);
}

/// Goes through what the text can stand for, the last operand first, until the instruction is valid.
static bool chooseKinds(AirInst *inst, uint32_t n)
{
    if (n == inst->numArgs)
        return AirInst_isValidForm(inst);
    static const uint8_t choices[][3] = { { AirArg_Imm, AirArg_BitImm, AirArg_FPImm32 }, { AirArg_BigImm, AirArg_BitImm64, AirArg_FPImm64 }, { AirArg_Addr, AirArg_SimpleAddr } };
    AirArg *arg = &AirInst_args(inst)[n];
    uint8_t read = arg->kind;
    for (int i = 0; i < 3; i++) {
        if (choices[i][0] != read)
            continue;
        for (int k = 0; k < 3 && choices[i][k]; k++) {
            if (choices[i][k] == AirArg_SimpleAddr && arg->offset)
                continue;
            arg->kind = choices[i][k];
            if (chooseKinds(inst, n + 1))
                return true;
        }
        arg->kind = read;
        return false;
    }
    return chooseKinds(inst, n + 1);
}

static void recordWidth(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)arg, (void)role, (void)bank;
    if (width == Width128)
        ((B3Procedure *)data)->usesSIMD = true;
}

static void takeInst(Reader *r, AirBasicBlock *block)
{
    size_t length = strcspn(r->at, " <\n");
    uint32_t opcode = 0;
    while (opcode < AirOpcode_count && (strlen(AirOpcode_name((AirOpcode)opcode)) != length || memcmp(AirOpcode_name((AirOpcode)opcode), r->at, length)))
        opcode++;
    if (opcode == AirOpcode_count) {
        fail(r, "an opcode");
        return;
    }
    r->at += length;
    AirInst inst = { .opcode = (uint16_t)opcode };
    inst.effects = take(r, "<Effects>");
    expect(r, " ");
    Vector(AirArg) args = { 0 };
    while (!r->error && *r->at && *r->at != '\n') {
        if (args.size)
            expect(r, ", ");
        Vector_append(r->arena, &args, takeArg(r));
    }
    if (r->error)
        return;
    AirInst_setArgs(r->code, &inst, args.size, args.data);
    if (opcode != Air_Patch && opcode != Air_ColdCCall && chooseKinds(&inst, 0) && !r->code->proc->usesSIMD)
        AirInst_forEachArg(&inst, recordWidth, r->code->proc);
    AirBasicBlock_append(block, inst);
}

static void readBlock(Reader *r, AirBasicBlock *block)
{
    expect(r, ": ; frequency = ");
    if (r->error)
        return;
    char *end;
    block->frequency = strtod(r->at, &end);
    if (end == r->at) {
        fail(r, "a block frequency");
        return;
    }
    r->at = end;
    endOfLine(r);
    if (take(r, "b3    Predecessors: ")) {
        do
            Vector_append(r->arena, &block->predecessors, blockOf(r));
        while (take(r, ", "));
        endOfLine(r);
    }
    while (take(r, "b3      ")) {
        takeInst(r, block);
        endOfLine(r);
    }
    if (take(r, "b3    Successors: ")) {
        do
            Vector_append(r->arena, &block->successors, takeFrequentedBlock(r));
        while (take(r, ", "));
        endOfLine(r);
    }
}

static void readSlot(Reader *r)
{
    AirStackSlot *slot = takeSlot(r);
    if (!slot)
        return;
    expect(r, ": byteSize = ");
    slot->byteSize = (uint32_t)takeNumber(r);
    expect(r, ", offsetFromFP = ");
    slot->offsetFromFP = (int32_t)takeNumber(r);
    expect(r, AirStackSlot_isSpill(slot) ? ", kind = Spill" : ", kind = Locked");
    endOfLine(r);
}

static void readSpecial(Reader *r)
{
    ReadSpecial *special = (ReadSpecial *)takeSpecial(r);
    if (!special)
        return;
    expect(r, ": ");
    size_t length = strcspn(r->at, "\n");
    special->line = copy(r, r->at, length);
    r->at += length;
    endOfLine(r);
}

static void readCalleeSaves(Reader *r)
{
    Vector(RegisterAtOffset) saved = { 0 };
    do {
        RegisterAtOffset one = { .width = Width64 };
        AirTmp tmp = takeTmp(r);
        if (r->error || !AirTmp_isReg(tmp)) {
            fail(r, "a physical callee-save register");
            return;
        }
        one.reg = AirTmp_reg(tmp);
        expect(r, " at ");
        one.offset = (int32_t)takeNumber(r);
        Vector_append(r->arena, &saved, one);
    } while (take(r, ", "));
    endOfLine(r);
    RegisterAtOffsetList *list = Arena_allocate(r->arena, sizeof *list + saved.size * sizeof *saved.data);
    list->count = saved.size;
    memcpy(list->registers, saved.data, saved.size * sizeof *saved.data);
    AirCode_setCalleeSaveRegisterAtOffsetList(r->code, list, NULL);
}

static void readCode(Reader *r)
{
    AirCode *c = r->code;
    if (take(r, "Air Entrypoints: ")) {
        do
            Vector_append(r->arena, &c->entrypoints, takeFrequentedBlock(r));
        while (take(r, ", "));
        endOfLine(r);
    }
    BitVector seen = { 0 };
    uint32_t entries = c->entrypoints.size;
    while (take(r, "b3  BB")) {
        AirBasicBlock *block = blockOf(r);
        if (r->error || !block)
            return;
        if (BitVector_set(r->arena, &seen, block->index)) {
            fail(r, "a block that was not there yet");
            return;
        }
        readBlock(r, block);
        if (r->error)
            return;
        if (block->insts.size && Vector_last(&block->insts).opcode == Air_EntrySwitch) {
            if (!block->successors.size || (entries && entries != block->successors.size)) {
                fail(r, "matching entry switch successors");
                return;
            }
            entries = block->successors.size;
        }
    }
    Vector_for(&c->blocks, i) {
        if (c->blocks.data[i] && !BitVector_get(&seen, i))
            fail(r, "a block that somebody jumps to");
    }
    c->proc->numEntrypoints = entries ? entries : 1;
    AirCode_setNumEntrypoints(c, c->proc->numEntrypoints);
    if (!c->blocks.size)
        fail(r, "a block");
    if (take(r, "Air Stack slots:\n")) {
        while (take(r, "Air     "))
            readSlot(r);
    }
    if (take(r, "Air Specials:\n")) {
        while (take(r, "Air     "))
            readSpecial(r);
    }
    Vector_for(&c->specials, i) {
        if (!c->specials.data[i])
            fail(r, "consecutive special numbers");
    }
    if (take(r, "Air Frame size: ")) {
        c->frameSize = (uint32_t)takeNumber(r);
        c->stackIsAllocated = take(r, " (Allocated)");
        endOfLine(r);
    }
    if (take(r, "Air Call arg area size: ")) {
        c->callArgAreaSize = (uint32_t)takeNumber(r);
        endOfLine(r);
    }
    if (take(r, "Air Callee saves: "))
        readCalleeSaves(r);
}

AirCode *AirReader_read(Arena *arena, const char **text, const char **error)
{
    B3Procedure *proc = Arena_allocate(arena, sizeof *proc);
    proc->arena = arena;
    proc->numEntrypoints = 1;
    Reader reader = { .arena = arena, .code = AirCode_new(proc), .at = *text, .line = *text };
    readCode(&reader);
    if (reader.error) {
        *text = reader.line;
        *error = reader.error;
        return NULL;
    }
    *text = reader.at;
    return reader.code;
}

bool AirReader_nextPhase(const char **text, char *after, char *before, size_t size)
{
    for (const char *line = *text; line; line = strchr(line, '\n')) {
        if (*line == '\n' && !*++line)
            break;
        const char *middle = strstr(line, ", before "), *end = strchr(line, '\n');
        if (strncmp(line, "Air after ", 10) || !middle || !end || middle > end || end[-1] != ':')
            continue;
        snprintf(after, size, "%.*s", (int)(middle - line - 10), line + 10);
        snprintf(before, size, "%.*s", (int)(end - 1 - middle - 9), middle + 9);
        *text = end + 1;
        return true;
    }
    return false;
}

bool AirReader_hasPatch(const AirCode *c)
{
    AirCode_forEachBlock(c, block) {
        Vector_for(&block->insts, i) {
            if (block->insts.data[i].opcode == Air_Patch)
                return true;
        }
    }
    return false;
}
