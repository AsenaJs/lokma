/// The reader of dumps of B3 (our own description, section 3). The form of the text: `dump` in b3/B3Procedure.cpp and in the files of the values (BSD, two clauses).
#include <ctype.h>
#include <setjmp.h>
#include "B3Reader.h"
#include "../../jsc/b3/B3Internal.h"

typedef struct Line { const char *begin, *end; B3Value *value; } Line;
typedef struct Edge { const char *line, *end; B3BasicBlock *block; } Edge;
typedef struct Reader {
    Arena *arena;
    B3Procedure *p;
    jmp_buf failed;
    const char *error, *line;
    Vector(B3Value *) byNumber;
    Vector(Line) lines;
} Reader;
typedef struct Text { const char *at, *end; } Text;

_Noreturn static void fail(Reader *r, const char *what)
{
    r->error = what;
    longjmp(r->failed, 1);
}

static bool take(Text *t, const char *what)
{
    size_t length = strlen(what);
    if ((size_t)(t->end - t->at) < length || memcmp(t->at, what, length))
        return false;
    t->at += length;
    return true;
}

static void want(Reader *r, Text *t, const char *what)
{
    if (!take(t, what))
        fail(r, what);
}

static uint64_t number(Reader *r, Text *t)
{
    if (t->at >= t->end || !isdigit((unsigned char)*t->at))
        fail(r, "a number");
    char *end;
    uint64_t result = strtoull(t->at, &end, 10);
    t->at = end;
    return result;
}

static uint8_t byte(Reader *r, Text *t)
{
    uint64_t n = number(r, t);
    if (n > UINT8_MAX)
        fail(r, "a byte");
    return (uint8_t)n;
}

static int64_t signedNumber(Reader *r, Text *t)
{
    bool isNegative = take(t, "-");
    uint64_t n = number(r, t);
    return (int64_t)(isNegative ? 0 - n : n);
}

static B3Type simpleType(Reader *r, Text *t)
{
    static const char *const names[] = { "Void", "Int32", "Int64", "Float", "Double", "V128" };
    for (uint32_t i = 0; i < 6; i++) {
        if (take(t, names[i]))
            return i;
    }
    fail(r, "a type");
}

static B3Type type(Reader *r, Text *t)
{
    bool singleton = take(t, "(");
    B3Type first = simpleType(r, t);
    if (singleton)
        want(r, t, ")");
    else if (!take(t, ", "))
        return first;
    Vector(B3Type) types = { 0 };
    Vector_append(r->arena, &types, first);
    if (!singleton) {
        do {
            B3Type next = simpleType(r, t);
            Vector_append(r->arena, &types, next);
        } while (take(t, ", "));
    }
    Vector_for(&r->p->tuples, i) {
        if (r->p->tuples.data[i].count == types.size && !memcmp(r->p->tuples.data[i].types, types.data, types.size * sizeof *types.data))
            return B3_Tuple | i;
    }
    return B3Procedure_addTuple(r->p, types.data, types.size);
}

static B3Kind kind(Reader *r, Text *t)
{
    const char *end = t->at;
    while (end < t->end && isalnum((unsigned char)*end))
        end++;
    size_t length = (size_t)(end - t->at);
    B3Opcode opcode = 0;
    for (; opcode < B3_NumOpcodes; opcode++) {
        if (strlen(B3Opcode_name(opcode)) == length && !memcmp(B3Opcode_name(opcode), t->at, length))
            break;
    }
    if (opcode == B3_NumOpcodes)
        fail(r, "an opcode");
    t->at = end;
    B3Kind result = B3Kind_make(opcode);
    if (take(t, "<")) {
        do {
            if (take(t, "Chill"))
                result.isChill = 1;
            else if (take(t, "Traps"))
                result.traps = 1;
            else if (take(t, "CloningForbidden"))
                result.isCloningForbidden = 1;
            else
                fail(r, "a bit of a kind");
        } while (take(t, ", "));
        want(r, t, ">");
    }
    return result;
}

static Reg reg(Reader *r, Text *t)
{
    if (take(t, "<none>"))
        return InvalidReg;
    want(r, t, "%");
    const char *end = t->at;
    while (end < t->end && isalnum((unsigned char)*end))
        end++;
    for (uint32_t i = 0; i < 64; i++) {
        const char *name = B3Reg_name((Reg)i);
        if (name && strlen(name) == (size_t)(end - t->at) && !memcmp(name, t->at, strlen(name))) {
            t->at = end;
            return (Reg)i;
        }
    }
    fail(r, "a register");
}

static RegisterSet registerSet(Reader *r, Text *t)
{
    RegisterSet result = { 0 };
    want(r, t, "[");
    while (!take(t, "]")) {
        Reg one = reg(r, t);
        if (one == InvalidReg)
            fail(r, "a physical register");
        result.bits |= RegisterSet_bit(one);
        if (take(t, ":upper"))
            result.upper |= RegisterSet_bit(one);
        take(t, ", ");
    }
    return result;
}

static B3HeapRange range(Reader *r, Text *t)
{
    if (take(t, "Top"))
        return B3_HEAP_TOP;
    if (take(t, "Bottom"))
        return B3_HEAP_BOTTOM;
    uint64_t begin = number(r, t);
    return (B3HeapRange){ begin, take(t, "...") ? number(r, t) : begin + 1 };
}

static B3ValueRep rep(Reader *r, Text *t)
{
    static const struct { const char *name; B3ValueRepKind kind; } names[] = {
        { "WarmAny", B3ValueRep_WarmAny }, { "ColdAny", B3ValueRep_ColdAny }, { "LateColdAny", B3ValueRep_LateColdAny }, { "SomeRegisterWithClobber", B3ValueRep_SomeRegisterWithClobber },
        { "SomeRegister", B3ValueRep_SomeRegister }, { "SomeEarlyRegister", B3ValueRep_SomeEarlyRegister }, { "SomeLateRegister", B3ValueRep_SomeLateRegister },
        { "Register(", B3ValueRep_Register }, { "LateRegister(", B3ValueRep_LateRegister }, { "StackArgument(", B3ValueRep_StackArgument }, { "Stack(", B3ValueRep_Stack },
        { "Constant(", B3ValueRep_Constant },
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (!take(t, names[i].name))
            continue;
        B3ValueRep result = B3ValueRep_make(names[i].kind);
        if (result.kind == B3ValueRep_Register || result.kind == B3ValueRep_LateRegister)
            result.reg = reg(r, t);
        else if (result.kind == B3ValueRep_Stack || result.kind == B3ValueRep_StackArgument)
            result.offset = (int32_t)signedNumber(r, t);
        else if (result.kind == B3ValueRep_Constant)
            result.value = signedNumber(r, t);
        else
            return result;
        want(r, t, ")");
        return result;
    }
    fail(r, "a rep");
}

static B3Value *valueOf(Reader *r, uint64_t index)
{
    if (index >= r->byNumber.size || !r->byNumber.data[index])
        fail(r, "a value that is there");
    return r->byNumber.data[index];
}

static bool child(Reader *r, Text *t, B3Value **result)
{
    bool isConstant = take(t, "$");
    if (isConstant) {
        while (t->at < t->end && *t->at != '(')
            t->at++;
        want(r, t, "(");
    }
    if (!take(t, "b@")) {
        if (isConstant)
            fail(r, "b@");
        return false;
    }
    *result = valueOf(r, number(r, t));
    if (isConstant)
        want(r, t, ")");
    return true;
}

static B3BasicBlock *blockOf(Reader *r, Text *t)
{
    want(r, t, "#");
    uint64_t index = number(r, t);
    if (index >= r->p->blocks.size || !r->p->blocks.data[index])
        fail(r, "a block that is there");
    return r->p->blocks.data[index];
}

static AirStackSlot *slotOf(Reader *r, uint64_t index)
{
    if (index > 10000000)
        fail(r, "a smaller slot number");
    AirCode *code = r->p->code;
    while (code->stackSlots.size <= index)
        Vector_append(r->arena, &code->stackSlots, (AirStackSlot *)NULL);
    if (!code->stackSlots.data[index]) {
        code->stackSlots.data[index] = Arena_allocate(r->arena, sizeof(AirStackSlot));
        code->stackSlots.data[index]->index = (uint32_t)index;
    }
    return code->stackSlots.data[index];
}

static B3Variable *variableOf(Reader *r, uint64_t index)
{
    if (index > 10000000)
        fail(r, "a smaller variable number");
    while (r->p->variables.size <= index)
        Vector_append(r->arena, &r->p->variables, (B3Variable *)NULL);
    if (!r->p->variables.data[index]) {
        r->p->variables.data[index] = Arena_allocate(r->arena, sizeof(B3Variable));
        r->p->variables.data[index]->index = (uint32_t)index;
    }
    return r->p->variables.data[index];
}

static bool effects(Reader *r, Text *t, B3Effects *e)
{
    Text begin = *t;
    *e = (B3Effects){ 0 };
    do {
        if (take(t, "Terminal"))
            e->terminal = true;
        else if (take(t, "ExitsSideways"))
            e->exitsSideways = true;
        else if (take(t, "ControlDependent"))
            e->controlDependent = true;
        else if (take(t, "ReadsImmutable"))
            e->readsImmutable = true;
        else if (take(t, "WritesLocalState"))
            e->writesLocalState = true;
        else if (take(t, "ReadsLocalState"))
            e->readsLocalState = true;
        else if (take(t, "WritesPinned"))
            e->writesPinned = true;
        else if (take(t, "ReadsPinned"))
            e->readsPinned = true;
        else if (take(t, "Fence"))
            e->fence = true;
        else if (take(t, "Writes:"))
            e->writes = range(r, t);
        else if (take(t, "Reads:"))
            e->reads = range(r, t);
        else {
            *t = begin;
            return false;
        }
    } while (take(t, "|"));
    return true;
}

static void separator(Reader *r, Text *t)
{
    if (t->at < t->end)
        want(r, t, ", ");
}

static void generator(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)jit;
    (void)params;
    (void)data;
    B3_unreachable("the generator of a text was called");
}

static void readStackmap(Reader *r, Text *t, B3StackmapValue *s)
{
    want(r, t, "generator = ");
    s->generator = generator;
    if (take(t, "0x")) {
        char *end;
        s->generatorData = (void *)(uintptr_t)strtoull(t->at, &end, 16);
        t->at = end;
    } else if (take(t, "#"))
        s->generatorData = (void *)(uintptr_t)(number(r, t) + 1);
    else if (take(t, "none") || take(t, "(nil)"))
        s->generator = NULL;
    else
        fail(r, "a generator");
    separator(r, t);
    if (take(t, "earlyClobbered = ")) {
        s->earlyClobbered = registerSet(r, t);
        want(r, t, ", lateClobbered = ");
        s->lateClobbered = registerSet(r, t);
        want(r, t, ", usedRegisters = ");
        s->usedRegisters = registerSet(r, t);
        separator(r, t);
    }
}

static void readPatchpoint(Reader *r, Text *t, B3PatchpointValue *patch)
{
    want(r, t, "resultConstraints = ");
    bool isList = take(t, "[");
    patch->resultConstraints.size = 0;
    if (t->at < t->end && *t->at != ',') {
        do
            Vector_append(r->arena, &patch->resultConstraints, rep(r, t));
        while (isList && take(t, ", "));
    }
    if (isList)
        want(r, t, "]");
    separator(r, t);
    if (take(t, "numGPScratchRegisters = ")) {
        patch->numGPScratchRegisters = (uint8_t)number(r, t);
        separator(r, t);
    }
    if (take(t, "numFPScratchRegisters = ")) {
        patch->numFPScratchRegisters = (uint8_t)number(r, t);
        separator(r, t);
    }
}

static void readConstant(Reader *r, Text *t, B3ConstValue *c)
{
    B3Opcode opcode = c->base.kind.opcode;
    if (opcode == B3_Const32)
        c->i32 = (int32_t)signedNumber(r, t);
    else if (opcode == B3_Const64)
        c->i64 = signedNumber(r, t);
    else if (opcode == B3_Const128) {
        c->v128[0] = number(r, t);
        want(r, t, ", ");
        c->v128[1] = number(r, t);
    } else {
        while (t->at < t->end && *t->at != '(')
            t->at++;
        want(r, t, "(");
        c->bits = number(r, t);
        want(r, t, ")");
    }
    separator(r, t);
}

static void readRanges(Reader *r, Text *t, B3MemoryValue *m, bool *hasRange)
{
    if (take(t, "width = ")) {
        uint64_t bits = number(r, t);
        if (bits != 8 && bits != 16 && bits != 32 && bits != 64)
            fail(r, "an atomic width");
        m->accessWidth = bits == 8 ? Width8 : bits == 16 ? Width16 : bits == 32 ? Width32 : Width64;
        separator(r, t);
    }
    m->offset = 0;
    if (take(t, "offset = ")) {
        m->offset = (int32_t)signedNumber(r, t);
        separator(r, t);
    }
    if (take(t, "range = ")) {
        m->range = range(r, t);
        *hasRange = true;
        separator(r, t);
    }
    m->fenceRange = B3_HEAP_BOTTOM;
    if (take(t, "fenceRange = ")) {
        m->fenceRange = range(r, t);
        separator(r, t);
    }
}

static void readOperands(Reader *r, Line *line)
{
    B3Value *v = line->value;
    B3Opcode opcode = v->kind.opcode;
    r->line = line->begin;
    Text text = { line->begin, line->end }, *t = &text;
    bool isStackmap = B3Opcode_isStackmap(opcode), hasRange = false;
    B3Value *one;
    while (!B3Value_isConstant(v) && child(r, t, &one)) {
        if (isStackmap) {
            want(r, t, ":");
            B3StackmapValue_append(r->p, (B3StackmapValue *)v, one, rep(r, t));
        } else if (v->shape == B3VarArgs)
            Vector_append(r->arena, &v->list, one);
        else {
            if (v->shape == 3)
                fail(r, "at most three children");
            v->child[v->shape++] = one;
        }
        separator(r, t);
    }
    if (B3Value_isConstant(v))
        readConstant(r, t, (B3ConstValue *)v);
    else if (isStackmap)
        readStackmap(r, t, (B3StackmapValue *)v);
    if (opcode == B3_Patchpoint)
        readPatchpoint(r, t, (B3PatchpointValue *)v);
    else if (B3Opcode_isMemory(opcode)) {
        B3MemoryValue *m = (B3MemoryValue *)v;
        if (opcode == B3_Store && v->shape)
            m->accessWidth = B3Type_width(v->child[0]->type);
        readRanges(r, t, m, &hasRange);
    } else if (opcode >= B3_MemoryMove && opcode <= B3_MemoryFill128) {
        B3BulkMemoryValue *b = (B3BulkMemoryValue *)v;
        want(r, t, "readRange = ");
        b->readRange = range(r, t);
        want(r, t, ", writeRange = ");
        b->writeRange = range(r, t);
        want(r, t, ", gcSafe = ");
        b->isGCSafe = take(t, "true");
        if (!b->isGCSafe)
            want(r, t, "false");
        separator(r, t);
    } else if (opcode == B3_ArgumentReg) {
        ((B3ArgumentRegValue *)v)->reg = reg(r, t);
        separator(r, t);
    } else if (opcode == B3_SlotBase) {
        if (!take(t, "stack"))
            want(r, t, "spill");
        ((B3SlotBaseValue *)v)->slot = slotOf(r, number(r, t));
        separator(r, t);
    } else if (opcode == B3_Set || opcode == B3_Get) {
        want(r, t, "var");
        ((B3VariableValue *)v)->variable = variableOf(r, number(r, t));
        separator(r, t);
    } else if (opcode == B3_Upsilon) {
        want(r, t, "^");
        if (!take(t, "(null)"))
            ((B3UpsilonValue *)v)->phi = valueOf(r, number(r, t));
        separator(r, t);
    } else if (opcode == B3_Extract || opcode == B3_BottomTuple) {
        want(r, t, "<<");
        int64_t index = signedNumber(r, t);
        if (opcode == B3_Extract)
            ((B3ExtractValue *)v)->index = (int32_t)index;
        separator(r, t);
    } else if (opcode == B3_Switch) {
        want(r, t, "cases = [");
        while (!take(t, "]")) {
            Vector_append(r->arena, &((B3SwitchValue *)v)->values, signedNumber(r, t));
            take(t, ", ");
        }
        separator(r, t);
    } else if (opcode >= B3_VectorExtractLane && opcode <= B3_VectorMulByElement) {
        B3SIMDValue *simd = (B3SIMDValue *)v;
        want(r, t, "lane = ");
        simd->lane = byte(r, t);
        want(r, t, ", signMode = ");
        simd->signMode = byte(r, t);
        want(r, t, ", imm = ");
        simd->immediate = byte(r, t);
        separator(r, t);
    } else if (opcode == B3_WasmAddress) {
        ((B3WasmAddressValue *)v)->pinned = reg(r, t);
        separator(r, t);
    } else if (opcode == B3_WasmBoundsCheck) {
        B3WasmBoundsCheckValue *bounds = (B3WasmBoundsCheckValue *)v;
        want(r, t, "offset = ");
        uint64_t offset = number(r, t);
        if (offset > UINT32_MAX)
            fail(r, "a 32-bit offset");
        bounds->offset = (uint32_t)offset;
        bounds->isMaximum = take(t, ", maximum = ");
        if (bounds->isMaximum)
            bounds->maximum = number(r, t);
        else {
            want(r, t, ", pinnedSize = ");
            bounds->pinnedSize = reg(r, t);
        }
        separator(r, t);
    }

    B3Effects e;
    if (effects(r, t, &e))
        separator(r, t);
    if (B3Opcode_isMemory(opcode)) {
        B3MemoryValue *m = (B3MemoryValue *)v;
        if (!hasRange)
            m->range = B3Opcode_isLoad(opcode) ? e.reads : e.writes;
        m->controlDependent = e.controlDependent;
        m->isImmutable = e.readsImmutable;
    } else if (opcode == B3_Fence) {
        ((B3FenceValue *)v)->read = e.reads;
        ((B3FenceValue *)v)->write = e.writes;
    } else if (opcode == B3_CCall)
        ((B3CCallValue *)v)->effects = e;
    else if (opcode == B3_Patchpoint)
        ((B3PatchpointValue *)v)->effects = e;
    if (t->at < t->end) {
        size_t length = (size_t)(t->end - t->at);
        char *origin = Arena_allocate(r->arena, length + 1);
        memcpy(origin, t->at, length);
        v->origin = origin;
    }
}

static void valueLine(Reader *r, Text t, B3BasicBlock *block)
{
    B3Type of = type(r, &t);
    want(r, &t, " b@");
    uint64_t index = number(r, &t);
    want(r, &t, " = ");
    B3Kind k = kind(r, &t);
    want(r, &t, "(");
    if (t.end[-1] != ')')
        fail(r, "the end of a value");
    if (index > 10000000)
        fail(r, "a smaller number");
    B3Value *v = B3Procedure_add(r->p, k, of, NULL, 0, NULL);
    v->index = (uint32_t)index;
    while (r->byNumber.size <= index)
        Vector_append(r->arena, &r->byNumber, (B3Value *)NULL);
    if (r->byNumber.data[index])
        fail(r, "a number only once");
    r->byNumber.data[index] = v;
    if (block)
        B3BasicBlock_append(r->p, block, v);
    Line line = { t.at, t.end - 1, v };
    Vector_append(r->arena, &r->lines, line);
}

static void blockLine(Reader *r, Text *t)
{
    uint64_t index = number(r, t);
    want(r, t, ": ; frequency = ");
    if (index > 10000000 || index < r->p->blocks.size)
        fail(r, "blocks in order");
    while (r->p->blocks.size < index)
        Vector_append(r->arena, &r->p->blocks, (B3BasicBlock *)NULL);
    char *end;
    B3Procedure_addBlock(r->p, strtod(t->at, &end));
    t->at = end;
}

static void successors(Reader *r, Text *t, B3BasicBlock *block)
{
    do {
        if (!take(t, "Then:") && !take(t, "Else:") && !take(t, "default->") && t->at < t->end && (isdigit((unsigned char)*t->at) || *t->at == '-')) {
            signedNumber(r, t);
            want(r, t, "->");
        }
        FrequencyClass frequency = take(t, "Rare:") ? FrequencyClass_Rare : FrequencyClass_Normal;
        B3BasicBlock_appendSuccessor(block, (B3FrequentedBlock){ blockOf(r, t), frequency });
    } while (take(t, ", "));
}

bool B3Reader_isForeignLine(const char *line)
{
    return !strncmp(line, "b3  Policy: ", 12) || !strncmp(line, "Byproducts:", 11) || !strncmp(line, "    DataSection at ", 19);
}

typedef enum Part { Part_Blocks, Part_Orphans, Part_Variables, Part_Slots } Part;

static void readLines(Reader *r, const char **text)
{
    if (strncmp(*text, "Opt Level: ", 11))
        fail(r, "an Opt Level header");
    Part part = Part_Blocks;
    Vector(Edge) edges = { 0 };
    const char *next;
    for (r->line = *text; *r->line; r->line = next) {
        const char *end = strchr(r->line, '\n');
        end = end ? end : r->line + strlen(r->line);
        next = *end ? end + 1 : end;
        Text line = { r->line, end }, *t = &line;
        if (take(t, "Opt Level: ")) {
            if (r->line != *text)
                break;
            r->p->optLevel = byte(r, t);
            if (t->at != t->end)
                fail(r, "the end of the Opt Level header");
            continue;
        }
        if (B3Reader_isForeignLine(r->line))
            continue;
        if (!take(t, "b3  "))
            break;
        if (take(t, "BB#")) {
            blockLine(r, t);
        } else if (take(t, "  Predecessors: ") || take(t, "  Successors: ")) {
            if (!r->p->blocks.size)
                fail(r, "a block before its edges");
            Edge edge = { r->line, end, Vector_last(&r->p->blocks) };
            Vector_append(r->arena, &edges, edge);
            continue;
        } else if (take(t, "Orphaned values:"))
            part = Part_Orphans;
        else if (take(t, "Variables:"))
            part = Part_Variables;
        else if (take(t, "Stack slots:"))
            part = Part_Slots;
        else if (take(t, "Has Quirks: True"))
            r->p->hasQuirks = true;
        else if (take(t, "Fast constants: ")) {
            while (t->at < t->end) {
                B3Kind k = kind(r, t);
                want(r, t, "(");
                if (k.opcode < B3_Const32 || k.opcode > B3_Const128 || k.isChill || k.traps || k.isCloningForbidden)
                    fail(r, "a constant opcode");
                B3Type of = k.opcode == B3_Const128 ? B3_V128 : k.opcode == B3_Const32 ? B3_Int32 : k.opcode == B3_Const64 ? B3_Int64 : k.opcode == B3_ConstFloat ? B3_Float : B3_Double;
                B3ConstValue constant = { .base = { .kind = k, .type = of } };
                if (of == B3_V128) {
                    constant.v128[0] = number(r, t);
                    want(r, t, ", ");
                    constant.v128[1] = number(r, t);
                } else
                    constant.bits = number(r, t);
                B3Procedure_addFastConstant(r->p, &constant.base);
                want(r, t, ")");
                separator(r, t);
            }
        } else if (take(t, "Pinned registers: "))
            r->p->code->pinnedRegs = registerSet(r, t);
        else {
            want(r, t, "    ");
            if (part == Part_Variables) {
                B3Type of = type(r, t);
                want(r, t, " var");
                variableOf(r, number(r, t))->type = of;
            } else if (part == Part_Slots) {
                uint8_t slotKind = take(t, "stack") ? StackSlotKind_Locked : StackSlotKind_Spill;
                if (slotKind == StackSlotKind_Spill)
                    want(r, t, "spill");
                AirStackSlot *slot = slotOf(r, number(r, t));
                slot->kind = slotKind;
                want(r, t, ": byteSize = ");
                slot->byteSize = (uint32_t)number(r, t);
                want(r, t, ", offsetFromFP = ");
                slot->offsetFromFP = (int32_t)signedNumber(r, t);
                want(r, t, slotKind == StackSlotKind_Spill ? ", kind = Spill" : ", kind = Locked");
            } else {
                if (part == Part_Blocks && !r->p->blocks.size)
                    fail(r, "a block before its values");
                valueLine(r, line, part == Part_Orphans ? NULL : Vector_last(&r->p->blocks));
                continue;
            }
        }
        if (t->at != t->end)
            fail(r, "the end of the line");
    }
    *text = r->line;

    Vector_for(&r->lines, i)
        readOperands(r, &r->lines.data[i]);
    Vector_for(&edges, i) {
        r->line = edges.data[i].line;
        Text line = { r->line, edges.data[i].end }, *t = &line;
        B3BasicBlock *block = edges.data[i].block;
        if (take(t, "b3    Successors: "))
            successors(r, t, block);
        else {
            want(r, t, "b3    Predecessors: ");
            do
                Vector_append(r->arena, &block->predecessors, blockOf(r, t));
            while (take(t, ", "));
        }
        if (t->at != t->end)
            fail(r, "the end of the edges");
    }

    uint32_t entries = 0;
    Vector_for(&r->p->blocks, i) {
        B3BasicBlock *block = r->p->blocks.data[i];
        if (!block || !block->values.size || Vector_last(&block->values)->kind.opcode != B3_EntrySwitch)
            continue;
        if (!block->successors.size || (entries && entries != block->successors.size))
            fail(r, "consistent entry switches");
        entries = block->successors.size;
    }
    if (entries)
        r->p->numEntrypoints = entries;

    r->p->values.size = 0;
    r->p->freeValues.size = 0;
    Vector_for(&r->byNumber, i)
        Vector_append(r->arena, &r->p->values, r->byNumber.data[i]);
    for (uint32_t i = r->byNumber.size; i--;) {
        if (!r->byNumber.data[i])
            Vector_append(r->arena, &r->p->freeValues, i);
    }
}

B3Procedure *B3Reader_read(Arena *arena, const char **text, const char **error)
{
    Reader *r = Arena_allocate(arena, sizeof *r);
    r->arena = arena;
    r->p = B3Procedure_new(arena);
    r->p->originPrinter = B3Reader_originPrinter;
    r->p->code = Arena_allocate(arena, sizeof *r->p->code);
    r->p->code->proc = r->p;
    r->p->code->arena = arena;
    r->line = *text;
    if (setjmp(r->failed)) {
        *text = r->line;
        *error = r->error;
        return NULL;
    }
    readLines(r, text);
    return r->p;
}

void B3Reader_originPrinter(const void *frontendData, B3Origin origin, void (*print)(void *, const char *), void *data)
{
    (void)frontendData;
    print(data, origin);
}

bool B3Reader_nextPhase(const char **text, char *after, char *before, size_t size)
{
    const char *at = *text;
    while ((at = strstr(at, "B3 after "))) {
        const char *name = at + strlen("B3 after "), *middle = strstr(name, ", before "), *end = strchr(name, '\n');
        bool isLine = at == *text || at[-1] == '\n';
        if (!isLine || !middle || !end || middle > end || end[-1] != ':' || strncmp(end + 1, "Opt Level: ", 11)) {
            at++;
            continue;
        }
        const char *second = middle + strlen(", before ");
        snprintf(after, size, "%.*s", (int)(middle - name), name);
        snprintf(before, size, "%.*s", (int)(end - 1 - second), second);
        *text = end + 1;
        return true;
    }
    return false;
}
