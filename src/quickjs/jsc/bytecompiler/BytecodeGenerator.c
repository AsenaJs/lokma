/// The generator of lokma-jit: stack code of quickjs-ng's parser in, JavaScriptCore's bytecode out. After bytecompiler/BytecodeGenerator.h and .cpp (three-clause BSD).
/// It is compiled in one unit with the parser, whose JSFunctionDef it reads.
///
/// First piece: the picture of the stack at each label. Every value on the stack is named by the instruction that made it; moving values makes no new name. Where two ways
/// meet with different names at the same depth, the generator writes that entry into one temporary on both ways.

/// StackAlignment.h: 16 bytes.
enum { stackAlignmentRegisters = 2 };
enum { StackName_Join = 1u << 31, StackName_ReturnAddress = 1u << 30 };
/// `position`: where the walk goes on. `order`: where the text stands among the others; not the same for the third expression of a `for` without a test, which the parser puts in front.
/// `isBodyOfLoop`: the second test of a loop jumps there, which no jump of the parser says.
typedef struct StackPicture { bool isReached, isQueued, isFinally, isBehindPattern, isBodyOfLoop; uint32_t jumps, depth, position, order; uint32_t *names; uint64_t *initialized; } StackPicture;
enum { ValueUse_None = UINT32_MAX, ValueSlot_Callee = 0xffff, ValueSlot_This = 0 };
/// What the pass before the walk finds out about a value: where its expression begins, who uses it last, and the place it ends up in: an argument of a call or a join.
/// `row`: the instruction that makes a list or an object of it. `rhs`: the second operand of an arithmetic instruction. `mustCopy`: a variable or constant that lies in a register of its own. `isTested`: a jump asks for it, as in `a && b` or for the default value of a pattern.
/// `assignment`: where the assignment begins whose value it is, if that is wanted afterwards; for who uses the value it begins there.
/// `place`, `follower`: which value of an object literal it is, and the next one.
typedef struct ValueInfo { uint32_t start, assignment, place, follower, lastUse, useCount, call, slot, joinLabel, joinDepth, row, rhs; bool isTested, mustCopy, isReadModify; } ValueInfo;
/// A loop with a test at its top. JavaScriptCore writes the test twice: once in front, and once more behind the body, where it jumps to the body. `again` is a label of ours in front of the
/// second one, everything that goes on with the next turn leads there. `test` and `testEnd` are positions, the last instruction of the test is the jump to `breakLabel`.
typedef struct GeneratorLoop { uint32_t test, testEnd, testLabel, breakLabel, bodyLabel, again; } GeneratorLoop;
/// A `switch` with a `case`. JavaScriptCore writes all tests first and then the clauses, or one instruction with a table in place of the tests; the parser has each clause behind its tests.
/// `tests`: the jump that ends each test, with the clause it leads to and the value if it is a constant. `clauses` has their labels, `defaultLabel` is where a value without a `case` goes.
typedef enum GeneratorSwitchKind { GeneratorSwitch_Chain, GeneratorSwitch_Immediate, GeneratorSwitch_ImmediateList, GeneratorSwitch_Character, GeneratorSwitch_CharacterList, GeneratorSwitch_String } GeneratorSwitchKind;
typedef struct GeneratorSwitchTest { uint32_t start, jump, clause; int32_t key; JSAtom text; } GeneratorSwitchTest;
typedef struct GeneratorSwitch {
    GeneratorSwitchKind kind;
    bool isPure;
    uint32_t position, end, defaultLabel;
    Vector(GeneratorSwitchTest) tests;
    Vector(uint32_t) clauses;
    /// Where a part of the text begins, and whether it is a test.
    Vector(struct SwitchPart { uint32_t start; bool isTest; }) parts;
} GeneratorSwitch;
/// A `try`, from the marks of the parser. `start`: the position of its first `catch` instruction. `rethrowLabel`: where the parser runs `finally` for an error and throws it again; here the
/// handler goes to the `finally` block at once. `endLabel`: behind all of it, ValueUse_None if no way of the program leads there. `hasFinally` is false for an empty block too: the parser takes the calls of it out.
typedef struct GeneratorTry { uint32_t start, catchStart, rethrow, finallyStart, rethrowLabel, finallyLabel, endLabel; bool hasCatch, hasFinally, isUsing; } GeneratorTry;
typedef enum StackPictureFault { StackPicture_Good, StackPicture_Underflow, StackPicture_DepthsDiffer, StackPicture_EndsWithoutJump, StackPicture_NoCatch } StackPictureFault;
#include "jsc/bytecode/BytecodeIntrinsicRegistry.h"
typedef enum RowStepKind { RowStep_Begin, RowStep_Index, RowStep_Element, RowStep_Spread, RowStep_Next, RowStep_EndOfList, RowStep_Text, RowStep_ToString, RowStep_Join, RowStep_RegExpPart, RowStep_RegExp } RowStepKind;
typedef struct RowStep { RowStepKind kind; uint32_t row, slot; } RowStep;
/// `apply`: the call that takes an argument list.
typedef struct ValueRow { uint32_t key, start, count, apply; BitVector spreads; bool isTemplate, isArgumentList, beginsEmpty; } ValueRow;
typedef struct ListItem { uint32_t list, position, index; bool isSpread; } ListItem;
/// `yield*` in the text of the parser: `label` stands for the way of a return(), which begins at `wayBack`.
typedef struct GeneratorDelegate { uint32_t wayBack, end, label; } GeneratorDelegate;
typedef struct StackPictures {
    HashMap delegates, asyncNexts;
    Vector(GeneratorDelegate) delegateList;
    HashMap iterationEnds, patterns, rowSteps, excludedNames;
    Vector(struct RowStep) steps;
    Vector(struct ValueRow) rows;
    Vector(struct ListItem) listItems;
    bool readsLists;
    JSFunctionDef *fd;
    Arena *arena;
    StackPicture *labels;
    Vector(uint32_t) queue;
    Vector(uint32_t) stack;
    uint32_t joins, joinsBelowTheTop, completionValues, initializersBehindPatterns;
    StackPictureFault fault;
    uint32_t faultPosition;
    /// `threads`: the position of a `dup` in front of a jump, and the label that the jump leads to when what stands there is thought through. Such a label may be none of the parser's:
    /// `labelCount` counts both, `splits` finds the added ones by position.
    HashMap threads, splits, infoOfName;
    /// By the position of a conditional jump: where its condition begins. `ends`: the instruction that ends at a position, for a look back.
    HashMap conditionStarts;
    uint32_t *ends;
    /// Where a value begins that `&&`, `||` or `??` keeps on the stack for what follows.
    Vector(uint32_t) logicalStarts;
    uint32_t labelCount, variableWords;
    /// `loopOfLabel`: by the label of the test and by `again`. `hints`: the positions where a turn begins. `lateLabels`: labels with an `order` of their own.
    Vector(GeneratorLoop) loops;
    HashMap loopOfLabel, hints, lateLabels;
    /// `switchTables`, `switchChains`: by the position of a `switch` that has a table, or none. `switchTests`: by the position of the jump that ends a test, the number of the switch and of the test.
    Vector(GeneratorSwitch *) switches;
    HashMap switchTables, switchChains, switchTests;
    Vector(GeneratorTry *) tries;
    HashMap tryOfStart, tryOfRethrowLabel, tryOfFinallyLabel;
    /// For each position its place in the text that is written, NULL if that is the same.
    uint32_t *orders;
    /// `allInitialized`: behind a `finally` block that no way leaves at its end stands code that never runs.
    uint64_t *initialized, *allInitialized;
    bool collects;
    SegmentedVector(ValueInfo, 32) infos;
    uint32_t *assignments;
} StackPictures;

/// What an instruction that only moves values does to them: how many it takes, and which of these it leaves, from the bottom. NULL for all others.
static const char *StackShuffle_for(int op)
{
    switch (op) {
    case OP_nip: return "2b";
    case OP_nip1: return "3bc";
    case OP_dup: return "1aa";
    case OP_dup1: return "2aab";
    case OP_dup2: return "2abab";
    case OP_dup3: return "3abcabc";
    case OP_insert2: return "2bab";
    case OP_insert3: return "3cabc";
    case OP_insert4: return "4dabcd";
    case OP_perm3: return "3bac";
    case OP_perm4: return "4cabd";
    case OP_perm5: return "5dabce";
    case OP_swap: return "2ba";
    case OP_swap2: return "4cdab";
    case OP_rot3l: return "3bca";
    case OP_rot3r: return "3cab";
    case OP_rot4l: return "4bcda";
    case OP_rot5l: return "5bcdea";
    }
    return NULL;
}

/// How many of the entries that an instruction takes are still there behind it, from the bottom.
static uint32_t StackPicture_entriesKept(int op)
{
    switch (op) {
    case OP_get_field2: case OP_get_array_el2: case OP_define_field: case OP_define_method: case OP_set_name: case OP_set_proto: case OP_define_method_computed:
    case OP_append: case OP_for_in_next:  case OP_define_private_field: return 1;
    case OP_check_brand:
    case OP_get_ref_value: case OP_define_array_el: case OP_set_name_computed: case OP_set_home_object: return 2;
    case OP_for_of_next: case OP_iterator_next: case OP_copy_data_properties: return 3;
    case OP_iterator_call: return 4;
    }
    return 0;
}

static ValueInfo *StackPictures_info(StackPictures *p, uint32_t name)
{
    bool isNew;
    uint64_t *index = HashMap_add(p->arena, &p->infoOfName, name, p->infos.size, &isNew);
    if (isNew)
        SegmentedVector_append(p->arena, &p->infos, (ValueInfo){ .start = ValueUse_None, .assignment = ValueUse_None, .follower = ValueUse_None, .call = ValueUse_None, .joinLabel = ValueUse_None, .row = ValueUse_None, .rhs = ValueUse_None });
    return SegmentedVector_at(&p->infos, *index);
}

/// The instruction that made a value; OP_label for a join.
static int StackPictures_opOf(const StackPictures *p, uint32_t name) { return name & StackName_Join ? OP_label : p->fd->byte_code.buf[(name >> 3) - 1]; }

/// Node::isPure(): a constant, or a variable in a register.
static bool StackPictures_isPure(const StackPictures *p, uint32_t name)
{
    switch (StackPictures_opOf(p, name)) {
    case OP_push_i32: case OP_push_const: case OP_push_atom_value: case OP_push_empty_string: case OP_push_bigint_i32: case OP_undefined: case OP_null: case OP_push_false: case OP_push_true:
    case OP_get_loc: case OP_get_loc_check: case OP_get_arg: return true;
    }
    return false;
}

/// Base and key of an assignment are copied if the right side is more than a constant or a variable (emitNodeForLeftHandSide()); what is assigned is, if somebody wants it afterwards.
static void StackPictures_readAssignment(StackPictures *p, const uint32_t *taken, uint32_t count)
{
    uint32_t value = taken[count - 1], rhs = value;
    ValueInfo *info = StackPictures_info(p, value);
    switch (StackPictures_opOf(p, value)) {
    case OP_inc: case OP_dec: case OP_post_inc: case OP_post_dec: return;
    }
    if (info->rhs != ValueUse_None && info->start <= StackPictures_info(p, taken[0])->start)
        rhs = info->rhs, info->isReadModify = true;
    info->mustCopy = info->useCount > 1;
    for (uint32_t i = 0; i + 1 < count; i++)
        StackPictures_info(p, taken[i])->mustCopy = !StackPictures_isPure(p, rhs) && StackPictures_opOf(p, taken[i]) >= 0;
}

static uint32_t StackPictures_begin(StackPictures *p, uint32_t name)
{
    const ValueInfo *info = StackPictures_info(p, name);
    return info->assignment < info->start ? info->assignment : info->start;
}

/// The iterator of a loop or a pattern and its `next` lie on the stack from its head to its end. What is done with them later begins where it stands: registers of a call that were taken at the head
/// would lie under values that are made in between.
static bool StackPictures_isOfIteration(const StackPictures *p, uint32_t name)
{
    int op = StackPictures_opOf(p, name);
    return op == OP_for_of_start || op == OP_for_await_of_start;
}

/// The value of an assignment is wanted afterwards: as a value it begins where the assignment does, in front of the object and the key.
static void StackPictures_keepAssigned(StackPictures *p, const uint32_t *taken, uint32_t count)
{
    uint32_t begin = StackPictures_begin(p, taken[count - 1]);
    for (uint32_t i = 0; i + 1 < count; i++)
        if ((taken[i] < StackName_ReturnAddress || taken[i] & StackName_Join) && StackPictures_begin(p, taken[i]) < begin)
            begin = StackPictures_begin(p, taken[i]);
    ValueInfo *value = StackPictures_info(p, taken[count - 1]);
    if (begin < value->start)
        value->assignment = begin;
}

static uint32_t StackPictures_order(const StackPictures *p, uint32_t position) { return p->orders && position <= p->fd->byte_code.size ? p->orders[position] : position; }

static void StackPictures_use(StackPictures *p, uint32_t name, uint32_t position, uint32_t call, uint32_t slot)
{
    ValueInfo *i = StackPictures_info(p, name);
    i->useCount++;
    if (StackPictures_order(p, position) > StackPictures_order(p, i->lastUse))
        i->lastUse = position;
    if (call != ValueUse_None && i->call == ValueUse_None)
        i->call = call, i->slot = slot;
}

static uint32_t StackCode_skipPositions(const JSFunctionDef *fd, uint32_t position)
{
    while (position < fd->byte_code.size && (fd->byte_code.buf[position] == OP_source_loc || fd->byte_code.buf[position] == OP_source_range))
        position += opcode_info[fd->byte_code.buf[position]].size;
    return position;
}

/// Where a jump ends that carries a value of which only `truth` counts, and whose target asks for that value again. False: somebody there wants the value itself.
static bool StackCode_threadJump(const JSFunctionDef *fd, uint32_t label, bool truth, uint32_t *target)
{
    const uint8_t *code = fd->byte_code.buf;
    uint32_t position = fd->label_slots[label].pos2;
    bool isCopy = false;

    for (uint32_t steps = 0; steps < 64; steps++) {
        position = StackCode_skipPositions(fd, position);
        switch (code[position]) {
        case OP_label:
            position += 5;
            break;
        case OP_goto:
            position = fd->label_slots[get_u32(code + position + 1)].pos2;
            break;
        case OP_dup:
            if (isCopy)
                return false;
            isCopy = true;
            position++;
            break;
        case OP_lnot:
            if (isCopy)
                return false;
            truth = !truth;
            position++;
            break;
        case OP_drop:
            *target = position + 1;
            return !isCopy;
        case OP_if_true: case OP_if_false: {
            bool jumps = (code[position] == OP_if_true) == truth;
            uint32_t next = jumps ? fd->label_slots[get_u32(code + position + 1)].pos2 : position + 5;
            if (!isCopy) {
                *target = next;
                return true;
            }
            isCopy = false;
            position = next;
            break;
        }
        default:
            return false;
        }
    }
    return false;
}

static void StackPictures_findThreads(StackPictures *p)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;

    for (uint32_t position = 0; position < fd->byte_code.size; position += opcode_info[code[position]].size) {
        uint32_t jump, drop, target;
        if (code[position] != OP_dup)
            continue;
        jump = StackCode_skipPositions(fd, position + 1);
        if (jump >= fd->byte_code.size || (code[jump] != OP_if_true && code[jump] != OP_if_false))
            continue;
        drop = StackCode_skipPositions(fd, jump + 5);
        if (drop >= fd->byte_code.size || code[drop] != OP_drop || !StackCode_threadJump(fd, get_u32(code + jump + 1), code[jump] == OP_if_true, &target))
            continue;
        uint64_t *label = HashMap_find(&p->splits, target);
        if (!label)
            label = HashMap_add(p->arena, &p->splits, target, p->labelCount++, NULL);
        HashMap_add(p->arena, &p->threads, position, *label, NULL);
    }
}

static bool StackCode_canBeRepeated(const JSFunctionDef *fd, uint32_t from, uint32_t to)
{
    const uint8_t *code = fd->byte_code.buf;
    for (; from < to; from += opcode_info[code[from]].size)
        switch (code[from]) {
        case OP_catch: case OP_for_of_start: case OP_for_in_start: case OP_for_await_of_start: case OP_gosub: case OP_yield: case OP_yield_star: case OP_async_yield_star: case OP_await:
            return false;
        }
    return true;
}

/// Reads the marks of the loops. A label that the pass adds is none of the parser's, as those of `splits`.
static void StackPictures_findLoops(StackPictures *p)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    Vector(struct OpenLoop { uint32_t kind, test, testEnd, step, body; }) open = { 0 };

    for (int i = 0; i < fd->mark_count; i++) {
        uint32_t position = fd->marks[i].pos;
        struct OpenLoop *l = open.size ? &Vector_last(&open) : NULL;
        switch ((int)js_source_mark(fd->marks[i].operand)) {
        case JS_MARK_LOOP:
            Vector_append(p->arena, &open, (struct OpenLoop){ js_source_mark_value(fd->marks[i].operand), ValueUse_None, ValueUse_None, ValueUse_None, ValueUse_None });
            break;
        case JS_MARK_LOOP_TEST: l->test = StackCode_skipPositions(fd, position); break;
        case JS_MARK_LOOP_TEST_END: l->testEnd = position; break;
        case JS_MARK_LOOP_STEP: l->step = StackCode_skipPositions(fd, position); break;
        case JS_MARK_LOOP_BODY:
            l->body = StackCode_skipPositions(fd, position);
            if (l->kind <= JS_LOOP_FOR && l->body < fd->byte_code.size)
                HashMap_add(p->arena, &p->hints, l->body + (l->kind != JS_LOOP_WHILE && code[l->body] == OP_label ? 5 : 0), 0, NULL);
            break;
        case JS_MARK_LOOP_END: {
            struct OpenLoop o = Vector_takeLast(&open);
            GeneratorLoop loop = { .test = o.test + 5, .testEnd = o.testEnd };
            if (o.kind == JS_LOOP_FOR && o.test == ValueUse_None && o.step != ValueUse_None && code[o.step] == OP_label)
                HashMap_add(p->arena, &p->lateLabels, get_u32(code + o.step + 1), position, NULL);
            if ((o.kind != JS_LOOP_WHILE && o.kind != JS_LOOP_FOR) || o.test == ValueUse_None || o.testEnd == ValueUse_None || o.testEnd < o.test + 11 || o.body >= fd->byte_code.size ||
                code[o.test] != OP_label || code[o.testEnd - 5] != OP_if_false || (o.kind == JS_LOOP_FOR && code[o.body] != OP_label) || !StackCode_canBeRepeated(fd, o.test, o.testEnd))
                break;
            loop.testLabel = get_u32(code + o.test + 1);
            loop.breakLabel = get_u32(code + o.testEnd - 4);
            if (o.kind == JS_LOOP_FOR)
                loop.bodyLabel = get_u32(code + o.body + 1);
            else {
                bool isNew;
                loop.bodyLabel = *HashMap_add(p->arena, &p->splits, o.body, p->labelCount, &isNew);
                p->labelCount += isNew;
            }
            loop.again = p->labelCount++;
            HashMap_add(p->arena, &p->lateLabels, loop.again, position - 5, NULL);
            HashMap_add(p->arena, &p->loopOfLabel, loop.testLabel, p->loops.size, NULL);
            HashMap_add(p->arena, &p->loopOfLabel, loop.again, p->loops.size, NULL);
            Vector_append(p->arena, &p->loops, loop);
            break;
        }
        }
    }
}

/// The constant of a test between its `dup` and its `strict_eq`: a whole number (`text` stays JS_ATOM_NULL) or a text.
static bool StackCode_switchConstant(const JSFunctionDef *fd, GeneratorSwitchTest *t)
{
    const uint8_t *code = fd->byte_code.buf;
    uint32_t position = StackCode_skipPositions(fd, t->start), value;
    if (code[position] != OP_dup)
        return false;
    value = StackCode_skipPositions(fd, position + 1);
    position = StackCode_skipPositions(fd, value + opcode_info[code[value]].size);
    switch (code[value]) {
    case OP_push_i32:
        t->key = get_i32(code + value + 1);
        if (code[position] == OP_neg && t->key != INT32_MIN) {
            t->key = -t->key;
            position = StackCode_skipPositions(fd, position + 1);
        }
        break;
    case OP_push_atom_value: t->text = get_u32(code + value + 1); break;
    case OP_push_empty_string: t->text = JS_ATOM_empty_string; break;
    default: return false;
    }
    return code[position] == OP_strict_eq && StackCode_skipPositions(fd, position + 1) == t->jump;
}

/// The length of a text. `first`: its first unit, if there is one.
static uint32_t JSAtom_length(JSContext *ctx, JSAtom atom, int32_t *first)
{
    if (__JS_AtomIsTaggedInt(atom)) {
        char digits[12];
        uint32_t length = snprintf(digits, sizeof digits, "%u", __JS_AtomToUInt32(atom));
        *first = digits[0];
        return length;
    }
    StringView text = StringImpl_view(JSAtom_impl(ctx->rt, atom));
    *first = text.length ? StringView_at(text, 0) : 0;
    return text.length;
}

/// From three cases on, all of them whole numbers or all of them texts. A table by distance if the values lie close together, else a list.
static GeneratorSwitchKind GeneratorSwitch_kindFor(JSContext *ctx, const JSFunctionDef *fd, GeneratorSwitch *w)
{
    uint32_t numbers = 0, characters = 0;
    int64_t low = INT32_MAX, high = INT32_MIN;

    if (w->tests.size < 3)
        return GeneratorSwitch_Chain;
    Vector_for(&w->tests, i) {
        GeneratorSwitchTest *t = &w->tests.data[i];
        int32_t first;
        if (!StackCode_switchConstant(fd, t))
            return GeneratorSwitch_Chain;
        if (t->text == JS_ATOM_NULL)
            numbers++;
        else if (JSAtom_length(ctx, t->text, &first) == 1)
            characters++, t->key = first;
        low = t->key < low ? t->key : low;
        high = t->key > high ? t->key : high;
    }
    if (numbers && numbers != w->tests.size)
        return GeneratorSwitch_Chain;
    if (!numbers && characters != w->tests.size)
        return GeneratorSwitch_String;
    bool isList = high - low > 1000 || (high - low) / w->tests.size >= 15;
    return numbers ? isList ? GeneratorSwitch_ImmediateList : GeneratorSwitch_Immediate : isList ? GeneratorSwitch_CharacterList : GeneratorSwitch_Character;
}

/// Whether the tests only read constants and variables, so that the value they are compared with can stay where it lies.
static bool GeneratorSwitch_isPure(const JSFunctionDef *fd, const GeneratorSwitch *w)
{
    const uint8_t *code = fd->byte_code.buf;
    Vector_for(&w->tests, i)
        for (uint32_t position = w->tests.data[i].start; position < w->tests.data[i].jump; position += opcode_info[code[position]].size)
            switch (code[position]) {
            case OP_source_loc: case OP_source_range: case OP_dup: case OP_strict_eq: case OP_push_i32: case OP_push_const: case OP_push_atom_value: case OP_push_empty_string: case OP_push_bigint_i32:
            case OP_undefined: case OP_null: case OP_push_false: case OP_push_true: case OP_get_loc: case OP_get_loc_check: case OP_get_arg: case OP_neg:
                break;
            default: return false;
            }
    return true;
}

/// The tests of a switch come first in the text, then the clauses. A switch inside of another lies in one part of it, so the outer one is ordered before.
static void StackPictures_orderSwitch(StackPictures *p, const GeneratorSwitch *w)
{
    uint32_t size = p->fd->byte_code.size, start = w->parts.data[0].start, order;

    if (!p->orders) {
        p->orders = Arena_allocate(p->arena, (size + 1) * sizeof *p->orders);
        for (uint32_t i = 0; i <= size; i++)
            p->orders[i] = i;
    }
    order = p->orders[start];
    for (int isTest = 1; isTest >= 0; isTest--)
        Vector_for(&w->parts, i)
            if (w->parts.data[i].isTest == isTest)
                for (uint32_t k = w->parts.data[i].start, end = i + 1 < w->parts.size ? w->parts.data[i + 1].start : w->end; k < end; k++)
                    p->orders[k] = order++;
}

static void StackPictures_findSwitches(StackPictures *p, JSContext *ctx)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    Vector(GeneratorSwitch *) open = { 0 };
    Vector(GeneratorSwitch *) all = { 0 };

    for (int i = 0; i < fd->mark_count; i++) {
        uint32_t position = fd->marks[i].pos;
        GeneratorSwitch *w = open.size ? Vector_last(&open) : NULL;
        int mark = js_source_mark(fd->marks[i].operand);
        bool isCase = mark == JS_MARK_SWITCH_CASE;
        if (mark == JS_MARK_SWITCH) {
            w = Arena_allocate(p->arena, sizeof *w);
            w->position = position;
            Vector_append(p->arena, &open, w);
            Vector_append(p->arena, &all, w);
            continue;
        }
        if (!isCase && mark != JS_MARK_SWITCH_CLAUSE && mark != JS_MARK_SWITCH_DEFAULT && mark != JS_MARK_SWITCH_END)
            continue;
        if (w->tests.size && Vector_last(&w->tests).jump == ValueUse_None && mark != JS_MARK_SWITCH_DEFAULT)
            Vector_last(&w->tests).jump = position - 5;
        if (mark == JS_MARK_SWITCH_END) {
            w->end = position;
            Vector_removeLast(&open);
        } else if (isCase) {
            if (!w->parts.size || !Vector_last(&w->parts).isTest)
                Vector_append(p->arena, &w->parts, (struct SwitchPart){ position - (w->tests.size && code[position - 5] == OP_label ? 5 : 0), true });
            Vector_append(p->arena, &w->tests, (GeneratorSwitchTest){ .start = position, .jump = ValueUse_None, .clause = w->clauses.size });
        } else {
            Vector_append(p->arena, &w->parts, (struct SwitchPart){ position, false });
            if (mark == JS_MARK_SWITCH_CLAUSE)
                Vector_append(p->arena, &w->clauses, position);
        }
    }
    Vector_for(&all, i) {
        GeneratorSwitch *w = all.data[i];
        bool isGood = w->tests.size && w->end > w->position;
        for (uint32_t k = 0; isGood && k < w->tests.size; k++) {
            const GeneratorSwitchTest *t = &w->tests.data[k];
            isGood = t->clause < w->clauses.size && t->jump > t->start && t->jump < w->end && code[t->jump] == (k + 1 < w->tests.size && w->tests.data[k + 1].clause == t->clause ? OP_if_true : OP_if_false);
        }
        if (!isGood)
            continue;
        w->defaultLabel = get_u32(code + Vector_last(&w->tests).jump + 1);
        w->kind = GeneratorSwitch_kindFor(ctx, fd, w);
        w->isPure = GeneratorSwitch_isPure(fd, w);
        StackPictures_orderSwitch(p, w);
        Vector_for(&w->clauses, k) {
            uint32_t position = w->clauses.data[k];
            if (code[position] == OP_label) {
                w->clauses.data[k] = get_u32(code + position + 1);
                continue;
            }
            bool isNew;
            w->clauses.data[k] = *HashMap_add(p->arena, &p->splits, position, p->labelCount, &isNew);
            p->labelCount += isNew;
        }
        HashMap_add(p->arena, w->kind ? &p->switchTables : &p->switchChains, w->position, p->switches.size, NULL);
        Vector_for(&w->tests, k)
            HashMap_add(p->arena, &p->switchTests, w->tests.data[k].jump, (uint64_t)p->switches.size << 32 | k, NULL);
        Vector_append(p->arena, &p->switches, w);
    }
}

static void StackPictures_findTries(StackPictures *p)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    Vector(uint32_t) open = { 0 };
    HashMap called = { 0 };

    for (uint32_t position = 0; position < fd->byte_code.size; position += opcode_info[code[position]].size)
        if (code[position] == OP_gosub)
            HashMap_add(p->arena, &called, get_u32(code + position + 1), 0, NULL);
    for (int i = 0; i < fd->mark_count; i++) {
        uint32_t position = fd->marks[i].pos;
        GeneratorTry *t = open.size ? p->tries.data[Vector_last(&open)] : NULL;
        switch ((int)js_source_mark(fd->marks[i].operand)) {
        case JS_MARK_TRY: {
            uint32_t parts = js_source_mark_value(fd->marks[i].operand);
            GeneratorTry *made = Arena_allocate(p->arena, sizeof *made);
            *made = (GeneratorTry){ .start = position, .catchStart = ValueUse_None, .finallyStart = ValueUse_None, .hasCatch = parts & JS_TRY_HAS_CATCH, .hasFinally = parts & JS_TRY_HAS_FINALLY, .isUsing = parts & JS_TRY_IS_USING };
            Vector_append(p->arena, &open, p->tries.size);
            Vector_append(p->arena, &p->tries, made);
            break;
        }
        case JS_MARK_TRY_CATCH: t->catchStart = position; break;
        case JS_MARK_TRY_RETHROW: t->rethrow = position; break;
        case JS_MARK_TRY_FINALLY: t->finallyStart = position; break;
        case JS_MARK_TRY_END:
            Vector_removeLast(&open);
            t->rethrow = StackCode_skipPositions(fd, t->rethrow);
            t->finallyStart = t->finallyStart == ValueUse_None ? ValueUse_None : StackCode_skipPositions(fd, t->finallyStart);
            if (t->start >= t->rethrow || code[t->start] != OP_catch || code[t->rethrow] != OP_label)
                break;
            t->rethrowLabel = get_u32(code + t->rethrow + 1);
            t->finallyLabel = t->finallyStart < fd->byte_code.size && code[t->finallyStart] == OP_label ? get_u32(code + t->finallyStart + 1) : ValueUse_None;
            t->hasFinally &= HashMap_find(&called, t->finallyLabel) != NULL;
            t->endLabel = code[position - 5] == OP_label ? get_u32(code + position - 4) : ValueUse_None;
            HashMap_add(p->arena, &p->tryOfStart, t->start, (uintptr_t)t, NULL);
            HashMap_add(p->arena, &p->tryOfRethrowLabel, t->rethrowLabel, (uintptr_t)t, NULL);
            if (t->hasFinally)
                HashMap_add(p->arena, &p->tryOfFinallyLabel, t->finallyLabel, (uintptr_t)t, NULL);
            break;
        }
    }
}

static const GeneratorTry *StackPictures_tryIn(const HashMap *map, uint32_t key)
{
    uint64_t *found = HashMap_find(map, key);
    return found ? (const GeneratorTry *)(uintptr_t)*found : NULL;
}

/// Whether the jump at `position` ends a test of a switch, and the label of its clause.
static bool StackPictures_isSwitchTest(const StackPictures *p, uint32_t position, uint32_t *clause)
{
    uint64_t *test = HashMap_find(&p->switchTests, position);
    if (!test)
        return false;
    const GeneratorSwitch *w = p->switches.data[*test >> 32];
    *clause = w->clauses.data[w->tests.data[(uint32_t)*test].clause];
    return true;
}

/// Where a `goto` leads: the next turn of a loop to the second test.
static uint32_t StackPictures_target(const StackPictures *p, uint32_t label, uint32_t position)
{
    uint64_t *loop = HashMap_find(&p->loopOfLabel, label);
    return loop && p->loops.data[*loop].testLabel == label && position > p->loops.data[*loop].test ? p->loops.data[*loop].again : label;
}

/// The value of the completion that a `finally` block finds is always the same register, whatever way leads there. Returns its name.
static uint32_t StackPictures_useCompletionValue(StackPictures *p, uint32_t label, uint32_t depth, uint32_t position)
{
    if (p->collects)
        StackPictures_use(p, p->stack.data[depth], position, ValueUse_None, 0);
    return StackName_Join | label << 8 | (depth & 255);
}

static void StackPictures_reach(StackPictures *p, uint32_t label, uint32_t dropped, uint32_t added, uint32_t addedName, uint32_t position)
{
    StackPicture *l = &p->labels[label];
    uint32_t kept = p->stack.size - dropped, depth = kept + added;
    bool isChanged = !l->isReached;

    if (l->isReached && l->depth != depth) {
        p->fault = StackPicture_DepthsDiffer;
        p->faultPosition = position;
        return;
    }
    if (!l->isReached) {
        l->isReached = true;
        l->depth = depth;
        l->names = Arena_allocate(p->arena, (depth + 1) * sizeof *l->names);
        l->initialized = Arena_allocate(p->arena, (p->variableWords + 1) * sizeof *l->initialized);
        memcpy(l->initialized, p->initialized, p->variableWords * sizeof *l->initialized);
    }
    if (l->isFinally && kept)
        p->stack.data[kept - 1] = StackPictures_useCompletionValue(p, label, kept - 1, position);
    if (p->collects) {
        l->jumps++;
        for (uint32_t i = 0; i < kept; i++) {
            if (l->names[i] == p->stack.data[i])
                continue;
            ValueInfo *info = StackPictures_info(p, p->stack.data[i]), *join = StackPictures_info(p, l->names[i]);
            info->useCount++;
            if (StackPictures_order(p, position) > StackPictures_order(p, info->lastUse))
                info->lastUse = position;
            if (info->joinLabel == ValueUse_None && !l->isFinally)
                info->joinLabel = label, info->joinDepth = i;
            if (StackPictures_begin(p, p->stack.data[i]) < join->start)
                join->start = StackPictures_begin(p, p->stack.data[i]);
        }
        return;
    }
    for (uint32_t i = 0; i < p->variableWords; i++) {
        isChanged |= (l->initialized[i] & ~p->initialized[i]) != 0;
        l->initialized[i] &= p->initialized[i];
    }
    for (uint32_t i = 0; i < depth; i++) {
        uint32_t name = i < kept ? p->stack.data[i] : addedName + (i - kept);
        if (l->names[i] == name)
            continue;
        if (isChanged && !l->names[i]) {
            l->names[i] = name;
        } else if (!(l->names[i] & StackName_Join) || (l->names[i] & ~StackName_Join) >> 8 != label) {
            l->names[i] = StackName_Join | label << 8 | (i & 255);
            isChanged = true;
            if (l->isFinally)
                p->completionValues++;
            else
                p->joins++, p->joinsBelowTheTop += i + 1 != depth;
        }
    }
    if (isChanged && !l->isQueued) {
        l->isQueued = true;
        Vector_append(p->arena, &p->queue, label);
    }
}

/// A name that has to be looked up, because an object of a `with` or of an eval may have it. The parser asks these objects one after the other and then writes the plain access; here all of it is
/// one instruction, whose values are named by the first question. `label` stands behind it at `end`. `plain`: where the plain access begins, which may also be an error or nothing at all.
typedef struct NameAccess { uint32_t first, plain, label, end; JSAtom name; int op; bool isBehindWith; } NameAccess;
static bool StackCode_nameAccess(const JSFunctionDef *fd, uint32_t position, NameAccess *a)
{
    const uint8_t *code = fd->byte_code.buf;
    uint32_t size = opcode_info[OP_get_loc].size;
    *a = (NameAccess){ 0 };
    while ((code[position] == OP_get_loc || code[position] == OP_get_var_ref) && position + size < fd->byte_code.size) {
        uint32_t asked = position + size;
        int op = code[asked];
        if (op < OP_with_get_var || op > OP_with_get_ref_undef)
            break;
        if (!a->first)
            a->first = asked, a->op = op, a->name = get_u32(code + asked + 1), a->label = get_u32(code + asked + 5);
        a->isBehindWith |= code[position] == OP_get_loc && fd->vars[get_u16(code + position + 1)].var_name == JS_ATOM__with_;
        position = asked + opcode_info[op].size;
    }
    a->plain = position;
    a->end = a->first ? fd->label_slots[a->label].pos2 - opcode_info[OP_label].size : position;
    return a->first != 0;
}

static bool GeneratorScopes_isEvalCode(const JSFunctionDef *fd) { return fd->is_eval && (fd->eval_type == JS_EVAL_TYPE_DIRECT || fd->eval_type == JS_EVAL_TYPE_INDIRECT); }

/// The parser's error for a `var` of an eval that meets a lexical variable. It cannot know whether a function lies between them: executeEval() asks the scopes before the text runs.
static bool StackCode_isLeftToExecuteEval(const JSFunctionDef *fd, uint32_t position)
{
    return fd->byte_code.buf[position] == OP_throw_error && fd->byte_code.buf[position + 5] == JS_THROW_VAR_REDECL && GeneratorScopes_isEvalCode(fd);
}

static uint32_t NameAccess_taken(const NameAccess *a) { return a->op == OP_with_put_var; }
static uint32_t NameAccess_given(const NameAccess *a) { return a->op == OP_with_put_var ? 0 : a->op == OP_with_get_var || a->op == OP_with_delete_var ? 1 : 2; }

static void StackPictures_followName(StackPictures *p, uint32_t position, const NameAccess *a)
{
    uint32_t start = position, name = (a->first + 1) << 3;
    if (NameAccess_taken(a)) {
        uint32_t value = Vector_takeLast(&p->stack);
        if (p->collects)
            StackPictures_use(p, value, position, ValueUse_None, 0);
    }
    for (uint32_t i = 0; i < NameAccess_given(a); i++) {
        if (p->collects)
            StackPictures_info(p, name + i)->start = start;
        Vector_append(p->arena, &p->stack, name + i);
    }
}

static void StackPictures_useInRow(StackPictures *p, uint32_t position, uint32_t i, uint32_t used, uint32_t *row, uint32_t *slot);
static void StackPictures_readListItem(StackPictures *p, uint32_t position);
static uint32_t StackPictures_followDelegate(StackPictures *p, uint32_t position);
static void StackPictures_findDelegates(StackPictures *p);
/// The label that the pass has added at `position`. The one through which the way began counts as passed, `entered`; ValueUse_None is a way that begins without a label. The parser's label at the same
/// position goes over into it: the text behind them is written once.
static uint64_t *StackPictures_splitAt(const StackPictures *p, uint32_t position, bool isBegin, uint32_t entered)
{
    uint64_t *split = HashMap_find(&p->splits, position);
    return split && isBegin && (entered == ValueUse_None || entered == *split) ? NULL : split;
}

/// From one place on, until the way ends. `undefined, dup, undefined, strict_eq, if_true` is how the parser puts the initializer behind its pattern: that jump is always taken.
static void StackPictures_follow(StackPictures *p, uint32_t position, uint32_t entered)
{
    const uint8_t *code = p->fd->byte_code.buf;
    uint32_t end = p->fd->byte_code.size;
    int before[4] = { 0 };

    for (uint32_t begin = position; !p->fault;) {
        uint64_t *split = StackPictures_splitAt(p, position, position == begin, entered), *thread, *table;
        const GeneratorTry *tried;
        uint32_t clause;
        if (split) {
            StackPictures_reach(p, *split, 0, 0, 0, position);
            return;
        }
        if ((table = HashMap_find(&p->switchTables, position))) {
            const GeneratorSwitch *w = p->switches.data[*table];
            if (p->collects)
                StackPictures_use(p, Vector_last(&p->stack), position, ValueUse_None, 0);
            Vector_for(&w->clauses, i)
                StackPictures_reach(p, w->clauses.data[i], 0, 0, 0, position);
            StackPictures_reach(p, w->defaultLabel, 0, 0, 0, position);
            return;
        }
        if (position >= end) {
            p->fault = StackPicture_EndsWithoutJump;
            p->faultPosition = position;
            return;
        }
        int op = code[position];
        const JSOpCode *info = op == OP_is_undefined ? &short_opcode_info(op) : &opcode_info[op];
        const uint8_t *operands = code + position + 1;
        uint32_t taken = info->n_pop, name = (position + 1) << 3;
        const char *shuffle = StackShuffle_for(op);

        if (op == OP_dup && p->stack.size && (thread = HashMap_find(&p->threads, position))) {
            uint32_t jump = StackCode_skipPositions(p->fd, position + 1);
            if (p->collects) {
                StackPictures_use(p, Vector_last(&p->stack), jump, ValueUse_None, 0);
                StackPictures_info(p, Vector_last(&p->stack))->isTested = true;
                *HashMap_add(p->arena, &p->conditionStarts, jump, 0, NULL) = StackPictures_begin(p, Vector_last(&p->stack));
            }
            StackPictures_reach(p, *thread, 1, 0, 0, jump);
            Vector_removeLast(&p->stack);
            position = StackCode_skipPositions(p->fd, jump + 5) + 1;
            continue;
        }

        NameAccess access;
        if (StackCode_nameAccess(p->fd, position, &access)) {
            if (p->stack.size < NameAccess_taken(&access)) {
                p->fault = StackPicture_Underflow;
                p->faultPosition = position;
                return;
            }
            StackPictures_followName(p, position, &access);
            memmove(before + 1, before, sizeof before - sizeof *before);
            before[0] = access.op;
            position = access.end;
            continue;
        }
        uint32_t behindDelegate = StackPictures_followDelegate(p, position);
        if (behindDelegate) {
            position = behindDelegate;
            continue;
        }
        if (info->fmt == OP_FMT_npop || info->fmt == OP_FMT_npop_u16)
            taken += get_u16(operands);
        if (op == OP_nip_catch) {
            uint32_t value = Vector_last(&p->stack), i = p->stack.size - 1;
            while (i > 0) {
                uint32_t n = p->stack.data[--i];
                if (!(n & (StackName_Join | StackName_ReturnAddress)) && (n & 7) == (code[(n >> 3) - 1] == OP_catch ? 0 : 2) &&
                    (code[(n >> 3) - 1] == OP_catch || code[(n >> 3) - 1] == OP_for_of_start || code[(n >> 3) - 1] == OP_for_await_of_start))
                    break;
                if (!i) {
                    p->fault = StackPicture_NoCatch;
                    p->faultPosition = position;
                    return;
                }
            }
            if (p->collects)
                StackPictures_use(p, value, position, ValueUse_None, 0);
            p->stack.size = i;
            Vector_append(p->arena, &p->stack, value);
            position += info->size;
            continue;
        }
        if (p->stack.size < taken) {
            p->fault = StackPicture_Underflow;
            p->faultPosition = position;
            return;
        }
        if (p->readsLists)
            StackPictures_readListItem(p, position);
        uint32_t start = position;
        if (p->collects && !shuffle && op != OP_drop) {
            bool isCall = op == OP_call || op == OP_call_method || op == OP_call_constructor || op == OP_eval || op == OP_import;
            for (uint32_t i = 0; i < taken; i++) {
                uint32_t used = p->stack.data[p->stack.size - taken + i], slot = i;
                if (used >= StackName_ReturnAddress && !(used & StackName_Join))
                    continue;
                if (op == OP_call || op == OP_eval)
                    slot = i ? i : ValueSlot_Callee;
                else if (op == OP_call_method || op == OP_call_constructor)
                    slot = i == 1 ? op == OP_call_method ? ValueSlot_Callee : ValueSlot_This : i ? i - 1 : op == OP_call_method ? ValueSlot_This : ValueSlot_Callee;
                else if (op == OP_import)
                    slot = i + 1;
                uint32_t row = isCall ? position : ValueUse_None;
                StackPictures_useInRow(p, position, i, used, &row, &slot);
                StackPictures_use(p, used, position, row, slot);
                StackPictures_info(p, used)->isTested |= op == OP_if_true || op == OP_if_false || op == OP_is_undefined_or_null || (op == OP_strict_eq && StackPictures_opOf(p, Vector_last(&p->stack)) == OP_undefined);
                if (op == OP_make_object || op == OP_array_from)
                    StackPictures_info(p, used)->row = position, StackPictures_info(p, used)->place = i;
                if (op == OP_make_object && i + 1 < taken)
                    StackPictures_info(p, used)->follower = p->stack.data[p->stack.size - taken + i + 1];
                if (StackPictures_begin(p, used) < start && !StackPictures_isOfIteration(p, used))
                    start = StackPictures_begin(p, used);
            }
            if (op == OP_put_field || op == OP_put_array_el)
                StackPictures_readAssignment(p, &p->stack.data[p->stack.size - taken], taken);
            if (taken == 2 && info->n_push == 1)
                StackPictures_info(p, name)->rhs = Vector_last(&p->stack);
            if (op == OP_call || op == OP_call_method)
                StackPictures_info(p, name)->rhs = p->stack.data[p->stack.size - taken + (op == OP_call_method)];
            if (op == OP_if_true || op == OP_if_false)
                *HashMap_add(p->arena, &p->conditionStarts, position, 0, NULL) = start;
        }
        if (p->collects && !shuffle)
            for (uint32_t i = StackPicture_entriesKept(op); i < info->n_push; i++)
                StackPictures_info(p, name + (i & 7))->start = start;
        if (op == OP_for_of_next && !HashMap_find(&p->iterationEnds, position))
            HashMap_add(p->arena, &p->patterns, p->stack.data[p->stack.size - 1 - operands[0]], 0, NULL);
        switch (op) {
        case OP_set_loc_uninitialized:
            p->initialized[get_u16(operands) / 64] &= ~(UINT64_C(1) << get_u16(operands) % 64);
            break;
        case OP_put_loc: case OP_set_loc: case OP_put_loc_check: case OP_put_loc_check_init:
            p->initialized[get_u16(operands) / 64] |= UINT64_C(1) << get_u16(operands) % 64;
            break;
        case OP_label:
            StackPictures_reach(p, get_u32(operands), 0, 0, 0, position);
            if (p->collects)
                p->labels[get_u32(operands)].jumps--;
            return;
        case OP_goto:
            StackPictures_reach(p, StackPictures_target(p, get_u32(operands), position), 0, 0, 0, position);
            return;
        case OP_if_true: case OP_if_false:
            if (StackPictures_isSwitchTest(p, position, &clause)) {
                StackPictures_reach(p, clause, 1, 0, 0, position);
                if (op == OP_if_true)
                    break;
                StackPictures_reach(p, get_u32(operands), 1, 0, 0, position);
                return;
            }
            StackPictures_reach(p, get_u32(operands), 1, 0, 0, position);
            if (op == OP_if_true && before[0] == OP_strict_eq && before[1] == OP_undefined && before[2] == OP_dup && before[3] == OP_undefined) {
                p->initializersBehindPatterns++;
                p->labels[get_u32(operands)].isBehindPattern = true;
                return;
            }
            break;
        case OP_catch:
            StackPictures_reach(p, get_u32(operands), 0, 1, name + 1, position);
            break;
        case OP_gosub:
            tried = StackPictures_tryIn(&p->tryOfFinallyLabel, get_u32(operands));
            if (tried && !tried->hasFinally)
                break;
            p->labels[get_u32(operands)].isFinally = true;
            StackPictures_reach(p, get_u32(operands), 0, 1, StackName_ReturnAddress | get_u32(operands), position);
            break;
        case OP_tail_call: case OP_tail_call_method: case OP_return: case OP_return_undef: case OP_return_async: case OP_throw:
            return;
        case OP_throw_error:
            if (StackCode_isLeftToExecuteEval(p->fd, position))
                break;
            return;
        case OP_ret:
            if ((tried = StackPictures_tryIn(&p->tryOfFinallyLabel, Vector_last(&p->stack) & ~StackName_ReturnAddress)) && tried->endLabel != ValueUse_None) {
                uint64_t *before = p->initialized;
                p->initialized = p->allInitialized;
                StackPictures_reach(p, tried->endLabel, 2, 0, 0, position);
                p->initialized = before;
            }
            return;
        }
        if (shuffle) {
            uint32_t moved[5];
            taken = shuffle[0] - '0';
            if (p->stack.size < taken) {
                p->fault = StackPicture_Underflow;
                p->faultPosition = position;
                return;
            }
            memcpy(moved, &p->stack.data[p->stack.size - taken], taken * sizeof *moved);
            if (p->collects && (op == OP_insert2 || op == OP_insert3 || op == OP_insert4))
                StackPictures_keepAssigned(p, moved, taken);
            p->stack.size -= taken;
            for (const char *s = shuffle + 1; *s; s++)
                Vector_append(p->arena, &p->stack, moved[*s - 'a']);
        } else {
            uint32_t kept = StackPicture_entriesKept(op);
            p->stack.size -= taken - kept;
            for (uint32_t i = kept; i < info->n_push; i++)
                Vector_append(p->arena, &p->stack, name + (i & 7));
        }
        if (op != OP_source_loc && op != OP_source_range) {
            memmove(before + 1, before, sizeof before - sizeof *before);
            before[0] = op;
        }
        position += info->size;
    }
}

static void StackPictures_enter(StackPictures *p, uint32_t label)
{
    StackPicture *l = &p->labels[label];
    p->stack.size = 0;
    for (uint32_t i = 0; i < l->depth; i++)
        Vector_append(p->arena, &p->stack, l->names[i]);
    memcpy(p->initialized, l->initialized, p->variableWords * sizeof *p->initialized);
    uint64_t *loop = HashMap_find(&p->loopOfLabel, label);
    if (loop && p->loops.data[*loop].again == label)
        StackPictures_reach(p, p->loops.data[*loop].testLabel, 0, 0, 0, l->position);
    else
        StackPictures_follow(p, l->position, label);
}

/// The one that stands first in the text: all ways that lead forward to a label are known before it is gone through. In another order a value that is chosen would get a second name at a later label.
static uint32_t StackPictures_takeFirstLabel(StackPictures *p)
{
    uint32_t first = 0;
    for (uint32_t i = 1; i < p->queue.size; i++)
        if (p->labels[p->queue.data[i]].order < p->labels[p->queue.data[first]].order || (p->labels[p->queue.data[i]].order == p->labels[p->queue.data[first]].order && p->queue.data[i] < p->queue.data[first]))
            first = i;
    uint32_t label = p->queue.data[first];
    p->queue.data[first] = p->queue.data[--p->queue.size];
    return label;
}

static void StackPictures_findIterations(StackPictures *p);
static void StackPictures_findRows(StackPictures *p);
/// Afterwards `labels` has what lies on the stack at each label that can be reached. False: the stack code cannot be read, `fault` says why.
static bool StackPictures_compute(StackPictures *p, Arena *arena, JSFunctionDef *fd)
{
    memset(p, 0, sizeof *p);
    p->fd = fd;
    p->arena = arena;
    p->labelCount = fd->label_count;
    p->variableWords = (fd->var_count + 63) / 64;
    p->initialized = Arena_allocate(arena, (p->variableWords + 1) * sizeof *p->initialized);
    p->allInitialized = Arena_allocate(arena, (p->variableWords + 1) * sizeof *p->allInitialized);
    memset(p->allInitialized, 255, p->variableWords * sizeof *p->allInitialized);
    StackPictures_findTries(p);
    StackPictures_findSwitches(p, fd->ctx);
    StackPictures_findLoops(p);
    StackPictures_findThreads(p);
    StackPictures_findIterations(p);
    StackPictures_findDelegates(p);
    p->labels = Arena_allocate(arena, (p->labelCount + 1) * sizeof *p->labels);
    for (int i = 0; i < fd->label_count; i++)
        p->labels[i].position = fd->label_slots[i].pos2;
    for (uint32_t i = 0; i < p->splits.size; i++)
        p->labels[p->splits.entries[i].value].position = p->splits.entries[i].key;
    for (uint32_t i = 0; i < p->loops.size; i++) {
        p->labels[p->loops.data[i].again].position = *HashMap_find(&p->lateLabels, p->loops.data[i].again);
        p->labels[p->loops.data[i].bodyLabel].isBodyOfLoop = true;
    }
    for (uint32_t i = 0; i < p->labelCount; i++) {
        uint64_t *late = HashMap_find(&p->lateLabels, i);
        p->labels[i].order = StackPictures_order(p, late ? *late : p->labels[i].position);
    }
    StackPictures_follow(p, 0, ValueUse_None);
    while (p->queue.size && !p->fault) {
        uint32_t label = StackPictures_takeFirstLabel(p);
        p->labels[label].isQueued = false;
        StackPictures_enter(p, label);
    }
    return !p->fault;
}

/// Whether the test in front of `position` chooses between the two values that meet at `end`: its jump ends between them. That of an `if` or a clause around a value such as `x?.a` leads further.
static bool StackPictures_isChoice(const StackPictures *p, uint32_t position, uint32_t end)
{
    const uint8_t *code = p->fd->byte_code.buf;
    uint32_t at = position, target;
    while (at && (code[p->ends[at]] == OP_source_loc || code[p->ends[at]] == OP_label))
        at = p->ends[at];
    if (!at || (code[p->ends[at]] != OP_if_true && code[p->ends[at]] != OP_if_false))
        return true;
    target = p->fd->label_slots[get_u32(code + p->ends[at] + 1)].pos2;
    return target > position && target <= end;
}

/// Where the condition in front of `position` begins, with what is tested before it by `&&` and `||`: such a test keeps its value for the next one (`dup`, a jump, `drop`), or jumps to one of the
/// two ways at once. A jump that leads further belongs to something around this choice. ValueUse_None: no condition stands there.
static uint32_t StackPictures_conditionInFront(const StackPictures *p, uint32_t position, bool isChoice)
{
    const uint8_t *code = p->fd->byte_code.buf;
    uint32_t behind = position, otherwise = ValueUse_None;
    for (uint32_t found = ValueUse_None;; isChoice = false) {
        uint32_t at = position;
        while (at && (code[p->ends[at]] == OP_source_loc || code[p->ends[at]] == OP_label))
            at = p->ends[at];
        if (!isChoice) {
            if (!at)
                return found;
            int op = code[p->ends[at]];
            if (op == OP_drop) {
                at = p->ends[at];
                while (at && code[p->ends[at]] == OP_source_loc)
                    at = p->ends[at];
            }
            if (!at || (code[p->ends[at]] != OP_if_true && code[p->ends[at]] != OP_if_false))
                return found;
            uint32_t target = p->fd->label_slots[get_u32(code + p->ends[at] + 1)].pos2;
            if (target != otherwise && (target <= at || target > behind))
                return found;
        } else if (at && (code[p->ends[at]] == OP_if_true || code[p->ends[at]] == OP_if_false))
            otherwise = p->fd->label_slots[get_u32(code + p->ends[at] + 1)].pos2;
        uint64_t *start = at ? HashMap_find(&p->conditionStarts, p->ends[at]) : NULL;
        if (!start)
            return isChoice ? ValueUse_None : found;
        found = position = *start;
        if (found == ValueUse_None)
            return found;
    }
}

/// `a ? b : c` begins with its condition, which is no part of the value. The first of its values that comes to the label stands behind the jump; that of `&&`, `||` and `??` is the condition itself.
static bool StackPictures_isLogical(const StackPictures *p, uint32_t start)
{
    Vector_for(&p->logicalStarts, i)
        if (p->logicalStarts.data[i] == start)
            return true;
    return false;
}

/// The second pass goes through the labels in the order of the text, so that a value has been seen before the one that is made of it.
struct LabelPlace { uint32_t order, label; };
static int LabelPlace_compare(const void *a, const void *b)
{
    const struct LabelPlace *x = a, *y = b;
    return x->order != y->order ? (x->order < y->order ? -1 : 1) : x->label < y->label ? -1 : x->label > y->label;
}

static uint32_t StackPictures_endOf(const StackPictures *p, uint32_t name) { return name & StackName_Join ? p->labels[(name & ~StackName_Join) >> 8].position : name >> 3; }

/// A value that is chosen begins with its condition, and so does everything around it. If the condition is not found, nobody may do anything at the beginning of these: it would stand in one of the ways.
static void StackPictures_findStartsOfJoins(StackPictures *p)
{
    for (uint32_t done = 0;;) {
        uint32_t name = 0, end = UINT32_MAX;
        for (uint32_t i = 0; i < p->infoOfName.size; i++) {
            uint32_t other = p->infoOfName.entries[i].key;
            if ((other & StackName_Join) && StackPictures_endOf(p, other) * 256 + (other & 255) > done && StackPictures_endOf(p, other) * 256 + (other & 255) < end)
                name = other, end = StackPictures_endOf(p, other) * 256 + (other & 255);
        }
        if (!name)
            return;
        done = end;
        ValueInfo *info = StackPictures_info(p, name);
        uint32_t from = info->start, begins;
        bool isLogical = false;
        if (from == ValueUse_None)
            continue;
        for (uint32_t i = 0; i < p->infoOfName.size && !isLogical; i++) {
            const ValueInfo *part = SegmentedVector_at(&p->infos, p->infoOfName.entries[i].value);
            isLogical = part->joinLabel == (name & ~StackName_Join) >> 8 && part->start == from && part->useCount > 1 && part->isTested;
        }
        if (isLogical) {
            Vector_append(p->arena, &p->logicalStarts, name);
            continue;
        }
        begins = StackPictures_isChoice(p, from, end / 256) ? StackPictures_conditionInFront(p, from, true) : from;
        for (uint32_t i = 0; i < p->infoOfName.size; i++) {
            ValueInfo *around = SegmentedVector_at(&p->infos, p->infoOfName.entries[i].value);
            if (around->start == from && StackPictures_endOf(p, p->infoOfName.entries[i].key) >= end / 256)
                around->start = begins;
        }
        for (uint32_t i = 0; i < p->conditionStarts.size; i++)
            if (p->conditionStarts.entries[i].value == from && p->conditionStarts.entries[i].key >= end / 256)
                p->conditionStarts.entries[i].value = begins;
    }
}

/// The frame of a function that is called lies on the arguments, which are lost with it: what is still read behind the call gets a register of its own and is copied into the frame.
static void StackPictures_keepWhatOutlivesItsCall(StackPictures *p)
{
    for (uint32_t i = 0; i < p->infos.size; i++) {
        ValueInfo *info = SegmentedVector_at(&p->infos, i);
        if (info->call != ValueUse_None && info->slot != ValueSlot_Callee && StackPictures_order(p, info->lastUse) > StackPictures_order(p, info->call))
            info->call = ValueUse_None;
    }
}

/// A variable as the value of an object literal is put into the object where the next value begins, so nobody can write it in between. If it is not known where that is, it is copied at once.
static void StackPictures_copyWhatWaitsForItsObject(StackPictures *p)
{
    for (uint32_t i = 0; i < p->infos.size; i++) {
        ValueInfo *info = SegmentedVector_at(&p->infos, i);
        if (info->follower != ValueUse_None && StackPictures_begin(p, info->follower) == ValueUse_None)
            info->mustCopy = true;
    }
}

/// The second pass, when the pictures no longer change: who uses each value.
static void StackPictures_collect(StackPictures *p)
{
    const uint8_t *code = p->fd->byte_code.buf;
    uint32_t count = 0, size = p->fd->byte_code.size, *starts = Arena_allocate(p->arena, (size + 1) * sizeof *starts);

    StackPictures_findRows(p);
    p->assignments = Arena_allocate(p->arena, (size + 1) * sizeof *p->assignments);
    p->ends = Arena_allocate(p->arena, (size + 1) * sizeof *p->ends);
    for (uint32_t position = 0; position < size; position += opcode_info[code[position]].size) {
        starts[StackPictures_order(p, position)] = position + 1;
        p->ends[position + opcode_info[code[position]].size] = position;
    }
    for (uint32_t i = 0; i < size; i++) {
        if (!starts[i])
            continue;
        p->assignments[starts[i] - 1] = count;
        switch (code[starts[i] - 1]) {
        case OP_put_loc: case OP_set_loc: case OP_put_loc_check: case OP_put_loc_check_init: case OP_set_loc_uninitialized: case OP_put_arg: case OP_set_arg:
        case OP_put_field: case OP_put_array_el: case OP_put_var: case OP_put_var_ref: case OP_set_var_ref: case OP_put_var_ref_check: case OP_put_ref_value: case OP_put_super_value:
            count++;
        }
    }
    p->assignments[size] = count;
    p->collects = true;
    memset(p->initialized, 0, p->variableWords * sizeof *p->initialized);
    p->stack.size = 0;
    StackPictures_follow(p, 0, ValueUse_None);
    struct LabelPlace *places = Arena_allocate(p->arena, (p->labelCount + 1) * sizeof *places);
    uint32_t reached = 0;
    for (uint32_t i = 0; i < p->labelCount; i++)
        if (p->labels[i].isReached)
            places[reached++] = (struct LabelPlace){ p->labels[i].order, i };
    qsort(places, reached, sizeof *places, LabelPlace_compare);
    for (uint32_t i = 0; i < reached; i++)
        StackPictures_enter(p, places[i].label);
    StackPictures_findStartsOfJoins(p);
    StackPictures_keepWhatOutlivesItsCall(p);
    StackPictures_copyWhatWaitsForItsObject(p);
}

/// The walk. A picture of the stack in registers takes the place of JavaScriptCore's tree: an instruction that only moves values writes nothing.
typedef struct RegisterID { VirtualRegister virtualRegister; int32_t refCount; bool isTemporary; } RegisterID;
/// `compare` is an instruction that is not written yet, because a jump may take it in: StackEntry_noCompare, or a comparison of `reg` and `rhs`.
enum { StackEntry_noCompare = numOpcodeIDs };
typedef struct StackEntry { RegisterID *reg, *rhs; uint32_t name; uint16_t compare; bool isNegated; } StackEntry;
typedef struct GeneratorLabel GeneratorLabel;
struct GeneratorLabel { uint32_t location; bool isBound, isReached; RegisterID **joinRegisters; StackEntry *stack; };
typedef enum GeneratorConstantKind {
    GeneratorConstant_Empty, GeneratorConstant_Undefined, GeneratorConstant_Null, GeneratorConstant_False, GeneratorConstant_True, GeneratorConstant_Int, GeneratorConstant_BigInt,
    GeneratorConstant_Atom, GeneratorConstant_Pool, GeneratorConstant_StandIn, GeneratorConstant_SymbolTable, GeneratorConstant_LinkTime, GeneratorConstant_Message, GeneratorConstant_RegExp,
    GeneratorConstant_OrderedHashTableSentinel
} GeneratorConstantKind;
typedef struct GeneratorConstant { GeneratorConstantKind kind; int32_t value; RegisterID reg; } GeneratorConstant;
/// The registers of a call: slots[0] is `this`, the highest, and each argument lies one below.
typedef struct CallArguments { RegisterID **slots; uint32_t count, argumentCount; bool hasThis; } CallArguments;
/// CompletionType. The number of a `break` or `continue` that leaves a `try` is made from the place of its first instruction (bytecodeOffsetToJumpID()).
enum { CompletionType_Normal, CompletionType_Throw, CompletionType_Return, CompletionType_NumberOfTypes };
/// A `try` with `finally` that is being written. `jumps`: those that go on from this block; `gosub` is the parser's call of the block, what stands behind it leads to the target. With a
/// `continuation` the way goes on in the text there, because more has to be done than to jump. `numberOfBreaksOrContinues` also counts those that go on into the `finally` around it.
/// `returnedBy`, `passedBy`: a call of the block that returns, or that goes on into the next one, ValueUse_None if there is none.
typedef struct FinallyContext {
    const GeneratorTry *source;
    /// `thrownValue`: what the block of a scope with `using` was entered with, NULL for a `finally` of the program.
    RegisterID *completionTypeRegister, *completionValueRegister, *thrownValue;
    uint32_t numberOfBreaksOrContinues, catchHandler, finallyHandler, returnedBy, passedBy;
    Vector(struct FinallyJump { int32_t jumpID; uint32_t gosub; GeneratorLabel *continuation; }) jumps;
} FinallyContext;
/// The registers of a `finally` that calls the methods of the resources, while it is written.
typedef struct GeneratorDisposal {
    RegisterID *thrownValue, *pendingError, *hasError, *disposeThrew, *needsAwait, *hasAwaited, *caughtException, *caughtValue, *suppressedError;
    bool hasAwaitUsing, sawAsync, isLastAsync;
} GeneratorDisposal;
/// What follows a call of a `finally` block: `gosubs` are the calls up to the end, this one first, and `end` the instruction that ends the way.
typedef enum FinallyWayKind { FinallyWay_Normal, FinallyWay_Jump, FinallyWay_Return, FinallyWay_Other } FinallyWayKind;
typedef struct FinallyWay { FinallyWayKind kind; Vector(uint32_t) gosubs; uint32_t end; } FinallyWay;
/// A `catch` of the program, a `finally` block, or the list that a `for of` has to close (`label` is ValueUse_None). `completionType` is written behind the `catch`, if it is a register.
typedef struct GeneratorHandler {
    uint32_t label, outer, target, line;
    bool isEmitted;
    RegisterID *completionTypeRegister;
    VirtualRegister exceptionRegister, thrownValueRegister;
    /// `catchLabel`: where the `catch` of a `using` goes on, a label of the generator. `keepsThrown`: `thrownValueRegister` was chosen by whoever made the handler.
    struct GeneratorLabel *catchLabel;
    bool keepsThrown;
    HandlerType type; RegisterID *iterator, *next, *iterable, *done; struct GeneratorLabel *rethrow; VirtualRegister kept;
    /// The handler of a whole function that waits: the error goes there. Its `label` is ValueUse_None too.
    struct GeneratorLabel *settle; } GeneratorHandler;
typedef struct GeneratorRange { uint32_t start, end, handler; } GeneratorRange;
typedef enum ResolvedVariableKind { ResolvedVariable_Local, ResolvedVariable_Argument, ResolvedVariable_Closure, ResolvedVariable_Global, ResolvedVariable_GlobalOrUndefined, ResolvedVariable_Brand, ResolvedVariable_ImportMeta } ResolvedVariableKind;
typedef struct ResolvedVariable { ResolvedVariableKind kind; uint32_t index; } ResolvedVariable;
/// A scope of the function. `scope` is the register that holds it while it is open, NULL if nobody captures a variable of it. `enter`, `leave`: where it is open in the stack code.
/// `isWith`: the scope of a `with` statement, which holds an object and no variables.
typedef struct GeneratorScope { struct SymbolTable *symbolTable; RegisterID *scope; uint32_t enter, leave; uint8_t kind; bool hasRegisters, isTurned, hasBrands, isWith; } GeneratorScope;
/// The two values that the parser keeps for a name that is read and then written: the first one is the scope in which the name was found, if it was looked up.
typedef struct NameReference { ResolvedVariableKind kind; uint32_t index; JSAtom name; bool isLookedUp; } NameReference;
typedef struct GeneratorVariable { uint8_t kind; uint32_t scope, offset; } GeneratorVariable;
/// A `for in`: the registers of its enumerator, and the instructions that lean on it. `local`: the variable of the loop, NULL if it is captured or something else than a variable.
typedef struct ForInContext {
    RegisterID *local, *base, *mode, *propertyOffset, *propertyName, *enumerator;
    uint32_t bodyBytecodeStartOffset, endLabel, assignment;
    Vector(uint32_t) instructions;
} ForInContext;
typedef struct GeneratorRegExp { uint32_t pattern, compiled; } GeneratorRegExp;
typedef struct GeneratorIdentifierSet { JSAtom *names; uint32_t count; } GeneratorIdentifierSet;
typedef struct ExcludedNames { Vector(JSAtom) names; Vector(RegisterID *) computed; } ExcludedNames;
typedef struct BytecodeGenerator BytecodeGenerator;
/// A function that waits is written in two parts, any other one as a whole.
typedef enum GeneratorPart { GeneratorPart_Whole, GeneratorPart_Wrapper, GeneratorPart_Body } GeneratorPart;
/// `owner`: the part that has the variable. Whole: each has its own, as for `this`.
typedef struct GeneratorPartVariable { uint8_t owner; bool isReadByBody, wasCaptured; } GeneratorPartVariable;
typedef struct GeneratorParts { bool isSplit; uint32_t split; GeneratorPartVariable *variables, *arguments; } GeneratorParts;
struct BytecodeGenerator {
    JSContext *ctx;
    JSFunctionDef *fd;
    Arena *arena;
    StackPictures pictures;
    /// Which part this is, set by the caller with `parts` (GeneratorParts_begin()). The body is written first: the wrapper asks `body` how many places it needs.
    GeneratorPart part;
    const GeneratorParts *parts;
    BytecodeGenerator *body;
    RegisterID bodyArguments[6], *generatorRegister, *promiseRegister, *settleType, *settleValue;
    GeneratorLabel *settleLabel;
    /// `baseHandler`: the one around the whole function, 0 if there is none. `coveredUntil`: up to there somebody has said already which handler counts.
    uint32_t yieldPoints, baseHandler, coverStart, coverHandler, coveredUntil;
    /// The text that grows. `unlinkedCodeBlock` is what it becomes: BytecodeGenerator_finish().
    UnlinkedCodeBlockGenerator codeBlock;
    UnlinkedCodeBlock *unlinkedCodeBlock;
    SegmentedVector(RegisterID, 32) calleeLocals;
    uint32_t firstTemporary, numCalleeLocals;
    RegisterID **variables, *parameters, scopeRegister, thisRegister;
    Vector(StackEntry) stack;
    GeneratorLabel *labels;
    HashMap constantIndex, calls, finallys, handlerOfName, handlerOfLabel;
    /// The register of a thrown value goes back when the text comes to this label.
    HashMap releases;
    SegmentedVector(GeneratorConstant, 32) constants;
    Vector(CallArguments *) callArguments;
    Vector(FinallyContext *) finallyContexts;
    GeneratorDisposal disposal;
    Vector(GeneratorHandler) handlers;
    /// The handlers in the order in which their labels got a place: exceptionHandlersToEmit.
    Vector(uint32_t) exceptionHandlersToEmit;
    Vector(GeneratorRange) ranges;
    /// How deep each entry of `exceptionHandlers` lies in others.
    Vector(uint32_t) handlerDepths;
    Vector(struct GeneratorJump { uint32_t offset, operand; GeneratorLabel *label; }) jumps;
    /// Tables of a switch, filled when all labels have a place. `switchKeys`: the texts of each table of texts in the order of its entries, whoever makes the cell enters them.
    Vector(struct GeneratorSwitchTable { uint32_t offset, index; const GeneratorSwitch *source; }) switchTables;
    Vector(JSAtom *) switchKeys;
    /// The instruction of the parser that is being written.
    uint32_t position;
    /// The values by the place where their expression begins, the outer ones first. There JavaScriptCore picks a register for some of them, before anything inside of them is written: it waits in
    /// `reserved`, by name. `functionRegisters`: the one for the callee, by the position of the call. `objects`: by the position of `make_object`. `evalScopes`: the scope in which a callee `eval` was found behind a `with`, by name.
    Vector(struct ValueStart { uint32_t start, end, name; bool isAssignment; }) valueStarts;
    HashMap firstValueStart, reserved, functionRegisters, objects, evalScopes;
    /// An object whose values are put in one by one: its register, where its first value lies on the picture, and how many are in it.
    Vector(struct GeneratorObject { RegisterID *reg; uint32_t depth, done; }) objectRows;
    Vector(ResolvedVariable) resolved;
    /// `resolvedAt`: the place in `resolved` for the offset of an instruction that reaches for a scope. `functions`: numbers in the constant pool of the parser.
    HashMap identifierIndex, functionIndex, resolvedAt;
    /// `ownedNames`: made by the generator, whoever takes the constants over frees them.
    Vector(JSAtom) identifiers, ownedNames;
    Vector(uint32_t) functions, loopHints;
    uint32_t line, column, encodedLine, encodedColumn, positions;
    /// The text of the expression that comes next, for the sentence of its error; it is over when the instruction that can throw has been written.
    uint32_t rangeStart, rangeEnd, encodedStart, encodedEnd;
    bool isRangeUsed;
    struct { bool isValid; uint32_t offset, count, width; OpcodeID op; int32_t operands[maxOpcodeOperands + 1]; } last;
    /// The place behind a `finally` that no way leaves at its end. If nothing stands there, the text ends with a `ret`.
    uint32_t deadEnd;
    uint32_t closing;
    RegisterID *handlerException;
    HashMap steppedPatterns, excludedOf, forInOfName;
    /// By the place in the constant pool of the parser: the name of a function, with `get` or `set` in the upper half, and which functions are constructors of a class.
    HashMap functionNames, classConstructors;
    RegisterID calleeRegister;
    /// JavaScriptCore writes a function twice, for a call and for `new`: whoever wants the text sets `specializationKind`. For `new` the register of `this` holds new.target at the entry.
    CodeSpecializationKind specializationKind;
    ConstructorKind constructorKind;
    /// Only for a derived class without a constructor of its own; elsewhere new.target is a variable of the parser.
    RegisterID *newTargetRegister;
    Vector(ForInContext *) openForIns, forInContextStack;
    /// Not narrower than this: enumerator_get_by_val and its neighbours, which may be written over.
    uint32_t smallestWidth;
    Vector(ExcludedNames) excludedLists;
    /// Between the end of a list and its op_call_varargs_with_spread, which reads the row itself.
    const struct ValueRow *spreadCall;
    Vector(GeneratorIdentifierSet) identifierSets;
    Vector(GeneratorRegExp) regExps;
    /// An instruction that was taken back and written again, perhaps with another length: its offset and the place behind it. Handlers that end or begin there move along.
    struct { bool isValid; uint32_t offset, behind; } rewritten;
    /// The loop whose test is being written the second time.
    const GeneratorLoop *repeated;
    bool argumentsAreShared, argumentsAreScoped, argumentsLengthOnly, isStopped, isOutOfMemory, mustRestoreScope;
    struct JSRuntime *vm;
    GeneratorScope *scopes;
    GeneratorVariable *variablePlaces, *argumentPlaces, *modulePlaces;
    Vector(uint32_t) lexicalScopeStack;
    Vector(uint32_t) scopeOrder;
    uint32_t varScope, outerScopeCount, fd_scopeCount;
    /// `hasWith`: the function has a `with` statement, all its variables are in scopes. `isLookedUp`: the name that is being written is Dynamic, even if it is a variable of this function.
    bool hasWith, isLookedUp;
    Vector(NameReference) references;
    /// The parser's variables for the objects of an eval, one more than their numbers: whoever runs today's engine beside the text needs them.
    uint32_t varObject, parameterVarObject;
    HashMap referenceOfName;
    void *origins, *names;
    JSAtom *importedNames;
    int variableCount, argumentsVar;
    uint32_t nameCount;
    RegisterID *argumentsRegister, *topLevelScopeRegister;
    bool isInitialization, isInPrologue, areDeclarationsWritten;
    HashMap functionDeclIndex;
    Vector(uint32_t) functionDecls;
    uint32_t wrongOrders, overlappingMoves, liftedCalls;
    int unwritten;
    /// Sequences of the parts N3 and N4 that are not written yet. False: nobody knows the instruction.
    bool (*emitStandIn)(BytecodeGenerator *g, int op, const uint8_t *operands, uint32_t position);
    void *standInData;
};

static RegisterID *RegisterID_ref(RegisterID *r)
{
    if (r)
        r->refCount++;
    return r;
}

static void RegisterID_deref(RegisterID *r)
{
    if (r)
        r->refCount--;
}

static RegisterID *BytecodeGenerator_newRegister(BytecodeGenerator *g)
{
    RegisterID *r = SegmentedVector_append(g->arena, &g->calleeLocals, (RegisterID){ .virtualRegister = -1 - (int32_t)g->calleeLocals.size });
    if (g->calleeLocals.size > g->numCalleeLocals)
        g->numCalleeLocals = g->calleeLocals.size;
    return r;
}

/// The caller gets it with one user.
static RegisterID *BytecodeGenerator_newTemporary(BytecodeGenerator *g)
{
    while (g->calleeLocals.size > g->firstTemporary && !SegmentedVector_last(&g->calleeLocals)->refCount)
        SegmentedVector_removeLast(&g->calleeLocals);
    RegisterID *r = BytecodeGenerator_newRegister(g);
    r->isTemporary = true;
    return RegisterID_ref(r);
}

static RegisterID *BytecodeGenerator_addConstant(BytecodeGenerator *g, GeneratorConstantKind kind, int32_t value)
{
    bool isNew;
    uint64_t *index = HashMap_add(g->arena, &g->constantIndex, (uint64_t)kind << 32 | (uint32_t)value, g->constants.size, &isNew);
    if (isNew)
        SegmentedVector_append(g->arena, &g->constants, (GeneratorConstant){ kind, value, { FirstConstantRegisterIndex + (int32_t)g->constants.size, 1, false } });
    return &SegmentedVector_at(&g->constants, *index)->reg;
}

static bool OpcodeID_hasUnaryArithProfile(OpcodeID op)
{
    return op == op_inc || op == op_dec || op == op_negate || op == op_to_number || op == op_to_numeric || op == op_bitnot || op == op_unsigned;
}

static uint32_t BytecodeGenerator_addIdentifier(BytecodeGenerator *g, JSAtom name)
{
    bool isNew;
    uint64_t *index = HashMap_add(g->arena, &g->identifierIndex, name, g->identifiers.size, &isNew);
    if (isNew)
        Vector_append(g->arena, &g->identifiers, name);
    return *index;
}

static uint32_t BytecodeGenerator_addFunctionDecl(BytecodeGenerator *g, uint32_t function)
{
    bool isNew;
    uint64_t *index = HashMap_add(g->arena, &g->functionDeclIndex, function, g->functionDecls.size, &isNew);
    if (isNew)
        Vector_append(g->arena, &g->functionDecls, function);
    return *index;
}

static uint32_t BytecodeGenerator_addFunctionExpr(BytecodeGenerator *g, uint32_t function)
{
    bool isNew;
    uint64_t *index = HashMap_add(g->arena, &g->functionIndex, function, g->functions.size, &isNew);
    if (isNew)
        Vector_append(g->arena, &g->functions, function);
    return *index;
}

/// A call whose value is dropped is written over behind it, so a `drop` keeps the text.
static void BytecodeGenerator_enterRange(BytecodeGenerator *g, int op, const uint8_t *operands)
{
    if (op == OP_source_range) {
        g->rangeStart = get_u32(operands);
        g->rangeEnd = get_u32(operands + 4);
        g->isRangeUsed = false;
        return;
    }
    if (g->isRangeUsed && op == OP_drop)
        return;
    if (g->isRangeUsed || (g->rangeEnd && !js_op_has_source_range(op) && !js_op_keeps_source_range(op)))
        g->rangeStart = g->rangeEnd = 0, g->isRangeUsed = false;
    g->isRangeUsed = g->rangeEnd && js_op_has_source_range(op);
}

/// The place in the source of the instruction that comes next: one entry for each change, as those that cannot throw need none.
static void BytecodeGenerator_emitExpressionInfo(BytecodeGenerator *g, OpcodeID op)
{
    if (op == op_mov || op == op_jmp || op == op_ret || op == op_loop_hint || op == op_check_traps || op == op_enter || !g->line || (g->line == g->encodedLine && g->column == g->encodedColumn && g->rangeStart == g->encodedStart && g->rangeEnd == g->encodedEnd))
        return;
    ExpressionInfoEncoder_encode(&g->codeBlock.expressionInfoEncoder, g->codeBlock.writer.position, g->line, g->column, g->rangeStart, g->rangeEnd);
    g->encodedStart = g->rangeStart;
    g->encodedEnd = g->rangeEnd;
    g->encodedLine = g->line;
    g->encodedColumn = g->column;
    g->positions++;
}

/// Without the operands that the generator counts itself: profiles and the number of the metadata record. A name comes as an atom and a function as its place in the constant pool; both
/// become numbers of the UnlinkedCodeBlock here.
static uint32_t BytecodeGenerator_emitOperands(BytecodeGenerator *g, OpcodeID op, const int32_t *operands)
{
    UnlinkedCodeBlock *u = g->unlinkedCodeBlock;
    int32_t all[maxOpcodeOperands + 1];
    uint32_t count = 0;

    BytecodeGenerator_emitExpressionInfo(g, op);
    for (const char *letter = opcodeTraits[op].operands; *letter; letter++)
        switch (*letter) {
        case 'v': all[count++] = UnlinkedMetadataTable_addValueProfile(u->metadata); break;
        case 'p': all[count++] = OpcodeID_hasUnaryArithProfile(op) ? u->unaryArithProfileCount++ : u->binaryArithProfileCount++; break;
        case 'a': all[count++] = BytecodeGenerator_addIdentifier(g, *operands++); break;
        case 'f': all[count++] = op == op_new_func ? BytecodeGenerator_addFunctionDecl(g, *operands++) : BytecodeGenerator_addFunctionExpr(g, *operands++); break;
        default: all[count++] = *operands++;
        }
    if (op < numberOfBytecodesWithMetadata)
        all[count++] = UnlinkedMetadataTable_addEntry(u->metadata, op);
    if (op == op_resolve_scope || op == op_get_from_scope || op == op_put_to_scope)
        *HashMap_add(g->arena, &g->resolvedAt, g->codeBlock.writer.position, 0, NULL) = g->resolved.size - 1;
    if (op == op_loop_hint)
        Vector_append(g->arena, &g->loopHints, g->codeBlock.writer.position);
    u->hasCheckpoints |= opcodeTraits[op].checkpointCount != 0;
    if (u->hasCheckpoints)
        u->numTmps = maxNumCheckpointTmps;
    g->last.width = g->smallestWidth ? g->smallestWidth : 1;
    g->last.offset = JSInstructionStreamWriter_emitWithSmallestSizeRequirement(&g->codeBlock.writer, g->last.width, op, count, all);
    g->last.isValid = true;
    g->last.op = op;
    g->last.count = count;
    memcpy(g->last.operands, all, count * sizeof *all);
    return g->last.offset;
}
#define emit(g, op, ...) BytecodeGenerator_emitOperands((g), (op), (const int32_t[]){ __VA_ARGS__ })
#define R(r) ((r)->virtualRegister)

static void BytecodeGenerator_noteRewritten(BytecodeGenerator *g, uint32_t offset)
{
    if (!g->rewritten.isValid || offset <= g->rewritten.offset)
        g->rewritten = (__typeof__(g->rewritten)){ true, offset, g->codeBlock.writer.position };
}

static void BytecodeGenerator_emitMove(BytecodeGenerator *g, RegisterID *dst, RegisterID *src)
{
    if (dst == src)
        return;
    if (g->last.isValid && g->last.op == op_mov && g->last.operands[0] == R(dst) && g->last.operands[1] != R(dst) && R(src) != R(dst)) {
        JSInstructionStreamWriter_rewind(&g->codeBlock.writer, g->last.offset);
        emit(g, op_mov, R(dst), R(src));
        BytecodeGenerator_noteRewritten(g, g->last.offset);
        return;
    }
    emit(g, op_mov, R(dst), R(src));
}

static bool BytecodeGenerator_isOnPicture(const BytecodeGenerator *g, const RegisterID *r)
{
    Vector_for(&g->stack, i)
        if (g->stack.data[i].reg == r || g->stack.data[i].rhs == r)
            return true;
    return false;
}

/// Whether somebody still reads the register of a variable from the picture. The value of a `switch` lies there until its end, but nobody asks for it behind the tests.
static bool BytecodeGenerator_isWanted(BytecodeGenerator *g, const RegisterID *r)
{
    uint32_t now = StackPictures_order(&g->pictures, g->position);
    Vector_for(&g->stack, i)
        if ((g->stack.data[i].reg == r || g->stack.data[i].rhs == r) && StackPictures_order(&g->pictures, StackPictures_info(&g->pictures, g->stack.data[i].name)->lastUse) > now)
            return true;
    return false;
}

static RegisterID *BytecodeGenerator_reserved(BytecodeGenerator *g, uint32_t name)
{
    uint64_t *found = HashMap_find(&g->reserved, name);
    return found ? (RegisterID *)(uintptr_t)*found : NULL;
}

/// Keeps the user that the caller has.
static void BytecodeGenerator_reserve(BytecodeGenerator *g, uint32_t name, RegisterID *r) { *HashMap_add(g->arena, &g->reserved, name, 0, NULL) = (uintptr_t)r; }

/// What importModule gets: `this`, the name, the options, and the phase: 0 is `import()`, 1 `import.defer()`.
enum { ImportModule_phaseSlot = 3, ImportModule_argumentCount };
static bool StackPictures_beginsRow(const StackPictures *p, uint32_t position);
static bool BytecodeGenerator_makeRow(BytecodeGenerator *g, uint32_t key, CallArguments *c);
static CallArguments *BytecodeGenerator_callArguments(BytecodeGenerator *g, uint32_t call)
{
    bool isNew;
    uint64_t *index = HashMap_add(g->arena, &g->calls, call, g->callArguments.size, &isNew);
    if (!isNew)
        return g->callArguments.data[*index];
    CallArguments *c = Arena_allocate(g->arena, sizeof *c);
    if (BytecodeGenerator_makeRow(g, call, c))
        return c;
    uint32_t count = c->argumentCount = g->fd->byte_code.buf[call] == OP_import ? ImportModule_argumentCount : get_u16(g->fd->byte_code.buf + call + 1) + 1;
    count += (CallFrame_headerSizeInRegisters + count) % 2;
    c->slots = Arena_allocate(g->arena, (count + 1) * sizeof *c->slots);
    for (c->count = 0; c->count < count || (VirtualRegister_toLocal(R(c->slots[c->count - 1])) & 1); c->count++) {
        if (c->count > count)
            abort();
        c->slots[c->count] = BytecodeGenerator_newTemporary(g);
    }
    for (uint32_t i = 0; i < c->count / 2; i++) {
        RegisterID *r = c->slots[i];
        c->slots[i] = c->slots[c->count - 1 - i];
        c->slots[c->count - 1 - i] = r;
    }
    Vector_append(g->arena, &g->callArguments, c);
    return c;
}

static RegisterID *BytecodeGenerator_destination(BytecodeGenerator *g, uint32_t name, RegisterID *reusable);

static RegisterID *BytecodeGenerator_joinRegister(BytecodeGenerator *g, uint32_t label, uint32_t depth)
{
    GeneratorLabel *l = &g->labels[label];
    if (l->isBound || l->isReached)
        return l->isBound ? NULL : l->stack[depth].reg;
    if (!l->joinRegisters)
        l->joinRegisters = Arena_allocate(g->arena, (g->pictures.labels[label].depth + 1) * sizeof *l->joinRegisters);
    if (!l->joinRegisters[depth])
        l->joinRegisters[depth] = BytecodeGenerator_destination(g, StackName_Join | label << 8 | (depth & 255), NULL);
    return l->joinRegisters[depth];
}

/// Where a value is written: where its user wants it, else into the temporary of an operand that nobody else has (finalDestination()), else into a new one. With one user for the caller.
static RegisterID *BytecodeGenerator_destination(BytecodeGenerator *g, uint32_t name, RegisterID *reusable)
{
    ValueInfo info = *StackPictures_info(&g->pictures, name);
    RegisterID *r = BytecodeGenerator_reserved(g, name);

    if (r) {
        HashMap_remove(&g->reserved, name);
        return r;
    }
    if (info.joinLabel != ValueUse_None)
        r = BytecodeGenerator_joinRegister(g, info.joinLabel, info.joinDepth);
    else if (info.call != ValueUse_None && info.slot != ValueSlot_Callee)
        r = BytecodeGenerator_callArguments(g, info.call)->slots[info.slot];
    else if (info.call != ValueUse_None && HashMap_find(&g->functionRegisters, info.call))
        r = (RegisterID *)(uintptr_t)*HashMap_find(&g->functionRegisters, info.call);
    if (r && ((r->isTemporary && !BytecodeGenerator_isOnPicture(g, r)) || (info.joinLabel != ValueUse_None && !r->isTemporary)))
        return RegisterID_ref(r);
    if (reusable && reusable->isTemporary && reusable->refCount == 1)
        return RegisterID_ref(reusable);
    return BytecodeGenerator_newTemporary(g);
}

static RegisterID *BytecodeGenerator_assignedVariable(BytecodeGenerator *g, uint32_t position, uint32_t *behind);

/// `dst` of emitNode(): the register that the user of a value wants it in, NULL if any will do. `variable`: it is assigned to this one.
static RegisterID *BytecodeGenerator_requested(BytecodeGenerator *g, uint32_t name, RegisterID **variable)
{
    ValueInfo info = *StackPictures_info(&g->pictures, name);
    RegisterID *r = BytecodeGenerator_reserved(g, name);
    uint32_t behind;
    if (r)
        return r;
    if (info.joinLabel != ValueUse_None) {
        const GeneratorLabel *l = &g->labels[info.joinLabel];
        return l->isReached ? l->stack[info.joinDepth].reg : l->joinRegisters && l->joinRegisters[info.joinDepth] ? l->joinRegisters[info.joinDepth] :
            BytecodeGenerator_requested(g, StackName_Join | info.joinLabel << 8 | (info.joinDepth & 255), variable);
    }
    if (info.call != ValueUse_None && info.slot != ValueSlot_Callee && HashMap_find(&g->calls, info.call))
        return g->callArguments.data[*HashMap_find(&g->calls, info.call)]->slots[info.slot];
    if (info.call != ValueUse_None && info.slot == ValueSlot_Callee && HashMap_find(&g->functionRegisters, info.call))
        return (RegisterID *)(uintptr_t)*HashMap_find(&g->functionRegisters, info.call);
    if (variable && info.useCount == 1)
        *variable = BytecodeGenerator_assignedVariable(g, name & StackName_Join ? g->pictures.labels[(name & ~StackName_Join) >> 8].position : (name >> 3) - 1 + opcode_info[g->fd->byte_code.buf[(name >> 3) - 1]].size, &behind);
    return NULL;
}

static void BytecodeGenerator_writeCompare(BytecodeGenerator *g, StackEntry *e);
static void BytecodeGenerator_emitGetByVal(BytecodeGenerator *g, RegisterID *dst, RegisterID *base, RegisterID *property);
static void BytecodeGenerator_emitPutByVal(BytecodeGenerator *g, RegisterID *base, RegisterID *property, RegisterID *value);

/// A name that is an index is never cached: the instructions by value take it as a number. NULL: it is none.
static RegisterID *BytecodeGenerator_indexOfName(BytecodeGenerator *g, JSAtom name)
{
    JSFunctionDef *fd = g->fd;
    uint32_t index;
    if (__JS_AtomIsTaggedInt(name))
        return BytecodeGenerator_addConstant(g, GeneratorConstant_Int, __JS_AtomToUInt32(name));
    if (!JS_AtomIsArrayIndex(g->ctx, &index, name))
        return NULL;
    if (js_resize_array(g->ctx, (void **)&fd->cpool, sizeof *fd->cpool, &fd->cpool_size, fd->cpool_count + 1))
        crashBecauseMemoryIsExhausted("the constants of a function");
    fd->cpool[fd->cpool_count] = js_float64(index);
    return BytecodeGenerator_addConstant(g, GeneratorConstant_Pool, fd->cpool_count++);
}
static void BytecodeGenerator_emitGetNamed(BytecodeGenerator *g, RegisterID *dst, RegisterID *base, JSAtom name)
{
    RegisterID *index = BytecodeGenerator_indexOfName(g, name);
    if (index)
        BytecodeGenerator_emitGetByVal(g, dst, base, index);
    else
        emit(g, op_get_by_id, R(dst), R(base), (int32_t)name);
}
static void BytecodeGenerator_emitPutNamed(BytecodeGenerator *g, RegisterID *base, JSAtom name, RegisterID *value, bool isDirect)
{
    RegisterID *index = BytecodeGenerator_indexOfName(g, name);
    if (!index)
        emit(g, op_put_by_id, R(base), (int32_t)name, R(value), g->fd->is_strict_mode << 1 | isDirect);
    else if (isDirect)
        emit(g, op_put_by_val_direct, R(base), R(index), R(value), g->fd->is_strict_mode);
    else
        BytecodeGenerator_emitPutByVal(g, base, index, value);
}

/// Puts the values of an object that are finished into it, `count` of them. What is put needs no register any more.
static void BytecodeGenerator_putIntoObject(BytecodeGenerator *g, uint32_t position, uint32_t count)
{
    struct GeneratorObject *o = &g->objectRows.data[*HashMap_find(&g->objects, position)];
    const uint8_t *code = g->fd->byte_code.buf;
    for (; o->done < count; o->done++) {
        StackEntry *e = &g->stack.data[o->depth + o->done];
        uint32_t named = StackCode_skipPositions(g->fd, position + opcode_info[OP_make_object].size);
        for (uint32_t i = 0; i < o->done; i++)
            named = StackCode_skipPositions(g->fd, named + 5);
        BytecodeGenerator_writeCompare(g, e);
        BytecodeGenerator_emitPutNamed(g, o->reg, get_u32(code + named + 1), e->reg, true);
        RegisterID_deref(e->reg);
        e->reg = RegisterID_ref(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
    }
}

static void BytecodeGenerator_beginObject(BytecodeGenerator *g, uint32_t position, RegisterID *dst, uint32_t depth)
{
    dst = dst && dst->isTemporary ? RegisterID_ref(dst) : BytecodeGenerator_newTemporary(g);
    *HashMap_add(g->arena, &g->objects, position, 0, NULL) = g->objectRows.size;
    Vector_append(g->arena, &g->objectRows, (struct GeneratorObject){ dst, depth, 0 });
    emit(g, op_new_object, R(dst), get_u16(g->fd->byte_code.buf + position + 1));
}

/// Where the expression of a value begins: what its node does before it writes what is inside of it.
static void BytecodeGenerator_beginImport(BytecodeGenerator *g, uint32_t position)
{
    CallArguments *c = BytecodeGenerator_callArguments(g, position);
    if (!c->hasThis)
        BytecodeGenerator_emitMove(g, c->slots[0], BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
    c->hasThis = true;
}

/// `isAssignment`: not the value begins here but the assignment around it, which is what the row has at this place.
static void BytecodeGenerator_beginValue(BytecodeGenerator *g, uint32_t name, bool isAssignment)
{
    StackPictures *p = &g->pictures;
    const uint8_t *code = g->fd->byte_code.buf;
    ValueInfo info = *StackPictures_info(p, name);
    uint32_t position = (name >> 3) - 1;
    int op = StackPictures_opOf(p, name);
    RegisterID *variable = NULL, *dst;

    if (op != OP_label && !isAssignment && StackPictures_beginsRow(p, position))
        BytecodeGenerator_callArguments(g, position);
    if (!isAssignment && info.assignment != ValueUse_None)
        info.row = ValueUse_None;
    if (info.row != ValueUse_None && code[info.row] == OP_make_object) {
        uint64_t *object = HashMap_find(&g->objects, info.row);
        if (object)
            BytecodeGenerator_putIntoObject(g, info.row, info.place);
    } else if (info.row != ValueUse_None && info.joinLabel == ValueUse_None && info.call == ValueUse_None)
        BytecodeGenerator_reserve(g, name, BytecodeGenerator_newTemporary(g));
    if (isAssignment)
        return;
    dst = BytecodeGenerator_requested(g, name, &variable);
    switch (op) {
    case OP_label:
        if (dst || !info.useCount || p->labels[(name & ~StackName_Join) >> 8].isFinally || g->labels[(name & ~StackName_Join) >> 8].joinRegisters)
            return;
        BytecodeGenerator_reserve(g, name, variable && !StackPictures_isLogical(p, name) ? RegisterID_ref(variable) : BytecodeGenerator_newTemporary(g));
        return;
    case OP_get_field: case OP_get_length: case OP_get_array_el: case OP_delete:
        if (!dst && !variable && info.useCount)
            BytecodeGenerator_reserve(g, name, BytecodeGenerator_newTemporary(g));
        return;
    case OP_call_method:
    case OP_call: {
        uint32_t callee = info.rhs;
        int made = callee == ValueUse_None ? -1 : StackPictures_opOf(p, callee);
        if (op == OP_call && made != OP_get_var && made != OP_get_var_undef && made != OP_get_var_ref && made != OP_get_var_ref_check && made != OP_with_get_var)
            return;
        dst = dst && dst->isTemporary ? RegisterID_ref(dst) : BytecodeGenerator_newTemporary(g);
        *HashMap_add(g->arena, &g->functionRegisters, position, 0, NULL) = (uintptr_t)dst;
        if (made == OP_get_field2 || made == OP_with_get_ref || made == OP_with_get_ref_undef)
            BytecodeGenerator_callArguments(g, position);
        return;
    }
    case OP_import:
        BytecodeGenerator_beginImport(g, position);
        return;
    case OP_make_object:
        BytecodeGenerator_beginObject(g, position, dst, g->stack.size);
        return;
    }
}

/// Takes over the user that the caller has.
static void BytecodeGenerator_push(BytecodeGenerator *g, uint32_t name, RegisterID *r)
{
    Vector_append(g->arena, &g->stack, (StackEntry){ .reg = r, .name = name, .compare = StackEntry_noCompare });
    ValueInfo info = *StackPictures_info(&g->pictures, name);
    if (info.call != ValueUse_None && info.slot == ValueSlot_Callee && !HashMap_find(&g->calls, info.call)) {
        uint32_t result = (info.call + 1) << 3;
        int op = g->fd->byte_code.buf[info.call];
        bool isFree = StackPictures_info(&g->pictures, result)->useCount && !BytecodeGenerator_requested(g, result, NULL);
        if (isFree && (op == OP_call || op == OP_call_constructor))
            BytecodeGenerator_reserve(g, result, r->isTemporary ? RegisterID_ref(r) : BytecodeGenerator_newTemporary(g));
        CallArguments *c = BytecodeGenerator_callArguments(g, info.call);
        if (op != OP_call && op != OP_eval)
            return;
        if (!c->hasThis)
            BytecodeGenerator_emitMove(g, c->slots[0], BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
        c->hasThis = true;
    }
}

/// The value of an object literal is put into it where the next one begins: nobody assigns anything up to there.
static bool BytecodeGenerator_isPutInTime(BytecodeGenerator *g, uint32_t name)
{
    ValueInfo info = *StackPictures_info(&g->pictures, name);
    if (info.row == ValueUse_None || g->fd->byte_code.buf[info.row] != OP_make_object || name & StackName_Join)
        return false;
    uint32_t next = info.follower == ValueUse_None ? info.row : StackPictures_begin(&g->pictures, info.follower);
    return next != ValueUse_None && g->pictures.assignments[next] == g->pictures.assignments[(name >> 3) - 1];
}

/// Something that lies in a register already, a variable or a constant: written out only where its user wants it elsewhere, or where the variable is assigned before the use.
static void BytecodeGenerator_pushRegister(BytecodeGenerator *g, uint32_t name, RegisterID *r, bool needsCopy)
{
    ValueInfo info = *StackPictures_info(&g->pictures, name);
    if (info.useCount && (info.mustCopy || (needsCopy && !BytecodeGenerator_isPutInTime(g, name)) || BytecodeGenerator_reserved(g, name) || info.joinLabel != ValueUse_None || (info.call != ValueUse_None && info.slot != ValueSlot_Callee))) {
        RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_emitMove(g, dst, r);
        r = dst;
    } else
        RegisterID_ref(r);
    BytecodeGenerator_push(g, name, r);
}

static bool BytecodeGenerator_leftHandSideNeedsCopy(BytecodeGenerator *g, uint32_t name, uint32_t behind)
{
    uint32_t lastUse = StackPictures_info(&g->pictures, name)->lastUse;
    return StackPictures_order(&g->pictures, lastUse) < StackPictures_order(&g->pictures, behind) || g->pictures.assignments[lastUse] != g->pictures.assignments[behind];
}

static void BytecodeGenerator_writeCompare(BytecodeGenerator *g, StackEntry *e)
{
    static const uint16_t opposite[][2] = { { op_eq, op_neq }, { op_neq, op_eq }, { op_stricteq, op_nstricteq }, { op_nstricteq, op_stricteq }, { op_eq_null, op_neq_null }, { op_neq_null, op_eq_null } };
    if (e->compare == StackEntry_noCompare)
        return;
    RegisterID *lhs = e->reg, *rhs = e->rhs, *dst;
    OpcodeID op = e->compare;
    bool isNegated = e->isNegated;
    e->reg = e->rhs = NULL;
    dst = BytecodeGenerator_destination(g, e->name, lhs);
    for (uint32_t i = 0; isNegated && i < sizeof opposite / sizeof *opposite; i++)
        if (opposite[i][0] == op) {
            op = opposite[i][1];
            isNegated = false;
        }
    if (rhs)
        emit(g, op, R(dst), R(lhs), R(rhs));
    else
        emit(g, op, R(dst), R(lhs));
    if (isNegated)
        emit(g, op_not, R(dst), R(dst));
    RegisterID_deref(lhs);
    RegisterID_deref(rhs);
    e->reg = dst;
    e->compare = StackEntry_noCompare;
}

static StackEntry BytecodeGenerator_pop(BytecodeGenerator *g)
{
    BytecodeGenerator_writeCompare(g, &Vector_last(&g->stack));
    return Vector_takeLast(&g->stack);
}

static void BytecodeGenerator_drop(BytecodeGenerator *g)
{
    StackEntry e = Vector_takeLast(&g->stack);
    RegisterID_deref(e.reg);
    RegisterID_deref(e.rhs);
}

/// `offset` jumps to `label`: the distance is entered at the end.
static void BytecodeGenerator_recordJump(BytecodeGenerator *g, uint32_t offset, OpcodeID op, GeneratorLabel *label)
{
    Vector_append(g->arena, &g->jumps, (struct GeneratorJump){ offset, (uint32_t)(strchr(opcodeTraits[op].operands, 'j') - opcodeTraits[op].operands), label });
    g->last.isValid = false;
}

static void BytecodeGenerator_emitJump(BytecodeGenerator *g, GeneratorLabel *label) { BytecodeGenerator_recordJump(g, emit(g, op_jmp, 0), op_jmp, label); }

/// The picture of the way that jumps becomes that of the label. The moves happen all at once: what one of them overwrites and another reads is put aside first.
static bool BytecodeGenerator_reach(BytecodeGenerator *g, uint32_t label, bool onlyAsk)
{
    GeneratorLabel *l = &g->labels[label];
    StackPicture *picture = &g->pictures.labels[label];
    struct { RegisterID *dst, *src; } moves[picture->depth + 1];
    uint32_t count = 0;

    if (g->stack.size != picture->depth)
        abort();
    if (!l->isReached && !onlyAsk) {
        StackEntry *stack = Arena_allocate(g->arena, (picture->depth + 1) * sizeof *stack);
        for (uint32_t i = 0; i < picture->depth; i++) {
            stack[i] = g->stack.data[i];
            stack[i].name = picture->names[i];
            RegisterID_ref(stack[i].rhs);
            if (stack[i].name == (StackName_Join | label << 8 | (i & 255)) && stack[i].reg)
                stack[i].reg = BytecodeGenerator_joinRegister(g, label, i);
            else
                RegisterID_ref(stack[i].reg);
        }
        l->stack = stack;
        l->isReached = true;
    }
    for (uint32_t i = 0; i < picture->depth; i++) {
        RegisterID *dst, *src = g->stack.data[i].reg;
        if (l->isReached)
            dst = l->stack[i].reg;
        else
            dst = src && picture->names[i] == (StackName_Join | label << 8 | (i & 255)) ? BytecodeGenerator_joinRegister(g, label, i) : src;
        if (dst == src)
            continue;
        if (onlyAsk)
            return true;
        if (!dst || !src || (!dst->isTemporary && BytecodeGenerator_isWanted(g, dst)))
            g->wrongOrders++;
        else
            moves[count].dst = dst, moves[count++].src = src;
    }
    while (count) {
        uint32_t free = 0;
        for (; free < count; free++) {
            bool isRead = false;
            for (uint32_t i = 0; i < count; i++)
                isRead |= i != free && moves[i].src == moves[free].dst;
            if (!isRead)
                break;
            g->overlappingMoves++;
        }
        if (free == count) {
            RegisterID *aside = BytecodeGenerator_newTemporary(g), *source = moves[0].dst;
            emit(g, op_mov, R(aside), R(source));
            for (uint32_t i = 0; i < count; i++)
                if (moves[i].src == source)
                    moves[i].src = aside;
            continue;
        }
        BytecodeGenerator_emitMove(g, moves[free].dst, moves[free].src);
        moves[free] = moves[--count];
    }
    return false;
}

static void BytecodeGenerator_bind(BytecodeGenerator *g, GeneratorLabel *l)
{
    l->location = g->codeBlock.writer.position;
    l->isBound = true;
    g->last.isValid = false;
}

static OpcodeID OpcodeID_jumpFor(OpcodeID compare, bool truth)
{
    switch ((int)compare) {
    case op_less: return truth ? op_jless : op_jnless;
    case op_lesseq: return truth ? op_jlesseq : op_jnlesseq;
    case op_greater: return truth ? op_jgreater : op_jngreater;
    case op_greatereq: return truth ? op_jgreatereq : op_jngreatereq;
    case op_eq: return truth ? op_jeq : op_jneq;
    case op_neq: return truth ? op_jneq : op_jeq;
    case op_stricteq: return truth ? op_jstricteq : op_jnstricteq;
    case op_nstricteq: return truth ? op_jnstricteq : op_jstricteq;
    case op_eq_null: return truth ? op_jeq_null : op_jneq_null;
    case op_neq_null: return truth ? op_jneq_null : op_jeq_null;
    case op_is_undefined_or_null: return truth ? op_jundefined_or_null : op_jnundefined_or_null;
    }
    return truth ? op_jtrue : op_jfalse;
}

static void BytecodeGenerator_emitConditionalJump(BytecodeGenerator *g, const StackEntry *e, bool truth, GeneratorLabel *label)
{
    OpcodeID op = OpcodeID_jumpFor(e->compare, truth != e->isNegated);
    uint32_t offset = e->rhs ? emit(g, op, R(e->reg), R(e->rhs), 0) : emit(g, op, R(e->reg), 0);
    BytecodeGenerator_recordJump(g, offset, op, label);
}

/// Takes the value on top and jumps if it is `truth`.
static void BytecodeGenerator_branch(BytecodeGenerator *g, uint32_t label, bool truth)
{
    StackEntry e = Vector_takeLast(&g->stack);
    if (e.compare == StackEntry_noCompare && e.reg == BytecodeGenerator_addConstant(g, (truth != e.isNegated) ? GeneratorConstant_False : GeneratorConstant_True, 0)) {
        RegisterID_deref(e.reg);
        return;
    }
    if (BytecodeGenerator_reach(g, label, true)) {
        GeneratorLabel *past = Arena_allocate(g->arena, sizeof *past);
        BytecodeGenerator_emitConditionalJump(g, &e, !truth, past);
        BytecodeGenerator_reach(g, label, false);
        BytecodeGenerator_emitJump(g, &g->labels[label]);
        BytecodeGenerator_bind(g, past);
    } else {
        BytecodeGenerator_reach(g, label, false);
        BytecodeGenerator_emitConditionalJump(g, &e, truth, &g->labels[label]);
    }
    RegisterID_deref(e.reg);
    RegisterID_deref(e.rhs);
}

/// The instruction in front is written again with the variable as its target, if it gave this value and nobody else has it: `emitNode(local, node)`.
static void BytecodeGenerator_assign(BytecodeGenerator *g, RegisterID *variable, const StackEntry *e)
{
    if (e->reg == variable)
        return;
    if (BytecodeGenerator_isWanted(g, variable))
        g->wrongOrders++;
    if (e->reg->refCount > 1 && StackPictures_info(&g->pictures, e->name)->useCount == 1)
        Vector_for(&g->stack, i)
            if (g->stack.data[i].reg == e->reg && g->stack.data[i].name == e->name) {
                RegisterID_deref(e->reg);
                g->stack.data[i].reg = RegisterID_ref(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
            }
    if (g->last.isValid && e->reg->isTemporary && e->reg->refCount == 1 && opcodeTraits[g->last.op].operands[0] == 'w' && opcodeTraits[g->last.op].operands[1] != 'w' && g->last.operands[0] == R(e->reg)) {
        JSInstructionStreamWriter_rewind(&g->codeBlock.writer, g->last.offset);
        g->last.operands[0] = R(variable);
        g->last.offset = JSInstructionStreamWriter_emitWithSmallestSizeRequirement(&g->codeBlock.writer, g->last.width, g->last.op, g->last.count, g->last.operands);
        BytecodeGenerator_noteRewritten(g, g->last.offset);
        return;
    }
    BytecodeGenerator_emitMove(g, variable, e->reg);
}

static void BytecodeGenerator_resolve(BytecodeGenerator *g, ResolvedVariableKind kind, uint32_t index) { Vector_append(g->arena, &g->resolved, (ResolvedVariable){ kind, index }); }

#include "jsc/bytecompiler/BytecodeGeneratorScopes.c"

static FinallyContext *BytecodeGenerator_finallyContext(BytecodeGenerator *g, uint32_t label)
{
    uint64_t *index = HashMap_find(&g->finallys, label);
    return index ? g->finallyContexts.data[*index] : NULL;
}

/// The innermost handler of the picture, 0 if there is none. `without`: how many entries from the top do not count.
static uint32_t BytecodeGenerator_currentHandler(BytecodeGenerator *g, uint32_t without)
{
    for (uint32_t i = g->stack.size - without; i-- > 0;) {
        uint64_t *handler = g->stack.data[i].reg ? NULL : HashMap_find(&g->handlerOfName, g->stack.data[i].name);
        if (handler)
            return *handler;
    }
    return g->baseHandler;
}

static uint32_t BytecodeGenerator_addHandler(BytecodeGenerator *g, uint32_t name, GeneratorHandler handler)
{
    HashMap_add(g->arena, &g->handlerOfName, name, g->handlers.size, NULL);
    if (handler.label != ValueUse_None)
        *HashMap_add(g->arena, &g->handlerOfLabel, handler.label, 0, NULL) = g->handlers.size;
    Vector_append(g->arena, &g->handlers, handler);
    return g->handlers.size - 1;
}

static void BytecodeGenerator_cover(BytecodeGenerator *g, uint32_t start, uint32_t handler)
{
    uint32_t end = g->codeBlock.writer.position;
    if (g->rewritten.isValid && g->rewritten.offset < start) {
        if (g->ranges.size && Vector_last(&g->ranges).end == start)
            Vector_last(&g->ranges).end = g->rewritten.behind;
        start = g->rewritten.behind;
    }
    g->rewritten.isValid = false;
    if (start < g->coveredUntil)
        start = g->coveredUntil;
    if (!handler || start >= end)
        return;
    if (g->ranges.size && Vector_last(&g->ranges).handler == handler && Vector_last(&g->ranges).end == start)
        Vector_last(&g->ranges).end = end;
    else
        Vector_append(g->arena, &g->ranges, (GeneratorRange){ start, end, handler });
}

static OpcodeID OpcodeID_forArithmetic(int op)
{
    switch (op) {
    case OP_add: return op_add;
    case OP_sub: return op_sub;
    case OP_mul: return op_mul;
    case OP_div: return op_div;
    case OP_mod: return op_mod;
    case OP_pow: return op_pow;
    case OP_and: return op_bitand;
    case OP_or: return op_bitor;
    case OP_xor: return op_bitxor;
    case OP_shl: return op_lshift;
    case OP_sar: return op_rshift;
    case OP_shr: return op_urshift;
    }
    return numOpcodeIDs;
}

static OpcodeID OpcodeID_forCompare(int op)
{
    switch (op) {
    case OP_lt: return op_less;
    case OP_lte: return op_lesseq;
    case OP_gt: return op_greater;
    case OP_gte: return op_greatereq;
    case OP_eq: return op_eq;
    case OP_neq: return op_neq;
    case OP_strict_eq: return op_stricteq;
    case OP_strict_neq: return op_nstricteq;
    case OP_is_undefined_or_null: return op_is_undefined_or_null;
    }
    return numOpcodeIDs;
}

static void BytecodeGenerator_leaveForIn(BytecodeGenerator *g, uint32_t label);
static void BytecodeGenerator_enterLabel(BytecodeGenerator *g, uint32_t label)
{
    GeneratorLabel *l = &g->labels[label];
    StackPicture *picture = &g->pictures.labels[label];
    BytecodeGenerator_leaveForIn(g, label);
    BytecodeGenerator_bind(g, l);
    BytecodeGenerator_enterScopesOf(g, picture->position);
    bool isHandler = picture->isFinally;
    Vector_for(&g->handlers, i)
        isHandler |= i && g->handlers.data[i].label == label;
    if (isHandler)
        BytecodeGenerator_restoreScopeRegister(g);
    g->stack.size = 0;
    for (uint32_t i = 0; i < picture->depth; i++)
        Vector_append(g->arena, &g->stack, l->stack[i]);
    memcpy(g->pictures.initialized, picture->initialized, g->pictures.variableWords * sizeof *picture->initialized);
    uint64_t *handler = HashMap_find(&g->handlerOfLabel, label), *released = HashMap_find(&g->releases, label);
    if (released) {
        RegisterID_deref((RegisterID *)(uintptr_t)*released);
        *released = 0;
    }
    if (handler && !g->handlers.data[*handler].isEmitted) {
        GeneratorHandler *h = &g->handlers.data[*handler];
        RegisterID *unused = BytecodeGenerator_newTemporary(g);
        h->isEmitted = true;
        if (!h->keepsThrown)
            *(h->type == Handler_Finally ? &h->thrownValueRegister : &h->exceptionRegister) = R(unused);
        Vector_append(g->arena, &g->exceptionHandlersToEmit, *handler);
        RegisterID_deref(unused);
    }
}

static RegisterID *BytecodeGenerator_constantFor(BytecodeGenerator *g, int op, const uint8_t *operands)
{
    switch (op) {
    case OP_push_i32: return BytecodeGenerator_addConstant(g, GeneratorConstant_Int, get_i32(operands));
    case OP_push_bigint_i32: return BytecodeGenerator_addConstant(g, GeneratorConstant_BigInt, get_i32(operands));
    case OP_push_atom_value: return BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, get_u32(operands));
    case OP_push_empty_string: return BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, JS_ATOM_empty_string);
    case OP_push_const: return BytecodeGenerator_addConstant(g, GeneratorConstant_Pool, get_u32(operands));
    case OP_undefined: return BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0);
    case OP_null: return BytecodeGenerator_addConstant(g, GeneratorConstant_Null, 0);
    case OP_push_false: return BytecodeGenerator_addConstant(g, GeneratorConstant_False, 0);
    case OP_push_true: return BytecodeGenerator_addConstant(g, GeneratorConstant_True, 0);
    }
    return NULL;
}

/// The dead zones at the beginning of a scope come in the order of the declarations; the parser has them the other way round. The variable that is written at `position`.
static uint32_t StackPictures_uninitializedVariable(const StackPictures *p, uint32_t position)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    uint32_t end = position, first = position, size = opcode_info[OP_set_loc_uninitialized].size;
    while (first >= size && p->ends[first] == first - size && code[first - size] == OP_set_loc_uninitialized && get_u16(code + first - size + 1) > get_u16(code + first + 1) &&
        fd->vars[get_u16(code + first - size + 1)].scope_level == fd->vars[get_u16(code + first + 1)].scope_level)
        first -= size;
    while (code[end + size] == OP_set_loc_uninitialized && get_u16(code + end + size + 1) < get_u16(code + end + 1) &&
        fd->vars[get_u16(code + end + size + 1)].scope_level == fd->vars[get_u16(code + end + 1)].scope_level)
        end += size;
    return get_u16(code + first + (end - position) + 1);
}

/// Whether no jump leads to a label any more: the text goes over it.
static bool StackPictures_isPassed(const StackPictures *p, uint32_t label) { return p->labels[label].isReached && !p->labels[label].jumps && !p->labels[label].isBodyOfLoop && !HashMap_find(&p->loopOfLabel, label); }

/// Whether what the instruction gives is taken by a jump at once, so that both become one (fuseCompareAndJump()).
static bool BytecodeGenerator_canFuse(BytecodeGenerator *g, uint32_t position)
{
    const uint8_t *code = g->fd->byte_code.buf;
    while (code[position = StackCode_skipPositions(g->fd, position)] == OP_lnot || (code[position] == OP_label && StackPictures_isPassed(&g->pictures, get_u32(code + position + 1))))
        position += opcode_info[code[position]].size;
    return code[position] == OP_if_true || code[position] == OP_if_false || (code[position] == OP_dup && HashMap_find(&g->pictures.threads, position));
}

/// The variable that the instruction at `position` assigns, or NULL.
static RegisterID *BytecodeGenerator_assignedVariable(BytecodeGenerator *g, uint32_t position, uint32_t *behind)
{
    const uint8_t *code = g->fd->byte_code.buf;
    position = StackCode_skipPositions(g->fd, position);
    if (position >= g->fd->byte_code.size || (code[position] != OP_put_arg && code[position] != OP_put_loc && code[position] != OP_put_loc_check))
        return NULL;
    uint32_t index = get_u16(code + position + 1);
    *behind = position + 3;
    if (code[position] == OP_put_arg)
        return BytecodeGenerator_isParameterInScope(g, index) ? NULL : &g->parameters[index];
    if (code[position] == OP_put_loc || (code[position] == OP_put_loc_check && g->pictures.initialized[index / 64] >> index % 64 & 1))
        return g->variables[index];
    return NULL;
}

static void BytecodeGenerator_getVariable(BytecodeGenerator *g, uint32_t name, RegisterID *variable, uint32_t behind)
{
    BytecodeGenerator_pushRegister(g, name, variable, BytecodeGenerator_leftHandSideNeedsCopy(g, name, behind));
}

/// The new frame lies on everything above its `this`. JavaScriptCore takes the registers of a call when its expression begins, so that nothing above them is alive any more; where that did not
/// happen in time, because the function or the value of a choice came first, the arguments move above all that is still wanted.
static void BytecodeGenerator_liftArguments(BytecodeGenerator *g, CallArguments *c)
{
    bool isCovered = false;
    for (uint32_t i = VirtualRegister_toLocal(R(c->slots[0])) + 1; i < g->calleeLocals.size; i++)
        isCovered |= SegmentedVector_at(&g->calleeLocals, i)->refCount > 0;
    if (!isCovered)
        return;
    RegisterID *lifted[c->count + 1];
    uint32_t count = 0;
    while (count < c->count || (VirtualRegister_toLocal(R(lifted[count - 1])) & 1) != (VirtualRegister_toLocal(R(c->slots[0])) & 1)) {
        if (count > c->count)
            abort();
        lifted[count++] = BytecodeGenerator_newTemporary(g);
    }
    for (uint32_t i = 0; i < c->argumentCount; i++)
        BytecodeGenerator_emitMove(g, lifted[count - 1 - i], c->slots[i]);
    for (uint32_t i = 0; i < c->count; i++) {
        RegisterID_deref(c->slots[i]);
        c->slots[i] = lifted[count - 1 - i];
    }
    if (count > c->count)
        RegisterID_deref(lifted[0]);
    g->liftedCalls++;
}

/// Whether the value of the call that ends at `position` goes to a `return` and nothing else happens on the way. An empty `finally` block is the parser's own.
static bool StackCode_leadsToReturn(BytecodeGenerator *g, uint32_t position)
{
    const uint8_t *code = g->fd->byte_code.buf;
    for (uint32_t steps = 0; position < g->fd->byte_code.size && steps < g->fd->byte_code.size; steps++)
        switch (code[position]) {
        case OP_return: return true;
        case OP_goto:
            position = g->fd->label_slots[get_u32(code + position + 1)].pos2;
            break;
        case OP_gosub:
            if (StackPictures_tryIn(&g->pictures.tryOfFinallyLabel, get_u32(code + position + 1))->hasFinally)
                return false;
            position += opcode_info[OP_gosub].size;
            break;
        case OP_source_loc: case OP_source_range: case OP_nop: case OP_label: case OP_nip_catch:
            position += opcode_info[code[position]].size;
            break;
        default: return false;
        }
    return false;
}

/// m_allowTailCallOptimization at a call in tail position. `try`, `for-of` and an open `finally` have a handler; a `for-in` has none and takes the permission away as well.
static bool BytecodeGenerator_isTailCall(BytecodeGenerator *g, uint32_t position)
{
    const JSFunctionDef *fd = g->fd;
    if (!fd->is_strict_mode || fd->is_eval || fd->func_kind != JS_FUNC_NORMAL || g->specializationKind == CodeForConstruct || g->constructorKind != ConstructorKind_None ||
        BytecodeGenerator_currentHandler(g, 0))
        return false;
    Vector_for(&g->stack, i)
        if (g->stack.data[i].name < StackName_ReturnAddress && fd->byte_code.buf[(g->stack.data[i].name >> 3) - 1] == OP_for_in_start)
            return false;
    return StackCode_leadsToReturn(g, position + opcode_info[fd->byte_code.buf[position]].size);
}

/// `super(...)`: what is called came from get_super at once.
static bool BytecodeGenerator_isSuper(const BytecodeGenerator *g, const StackEntry *function)
{
    return function->name < StackName_ReturnAddress && g->fd->byte_code.buf[(function->name >> 3) - 1] == OP_get_super;
}

static void BytecodeGenerator_emitCall(BytecodeGenerator *g, int op, uint32_t name, uint32_t position)
{
    CallArguments *c = BytecodeGenerator_callArguments(g, position);
    uint32_t argc = c->argumentCount, first = g->stack.size - (argc - 1);
    StackEntry function, self = { 0 };
    OpcodeID call = op == OP_call_constructor ? op_construct : op_call;

    Vector_for(&g->stack, i)
        BytecodeGenerator_writeCompare(g, &g->stack.data[i]);
    for (uint32_t i = argc; --i;)
        BytecodeGenerator_emitMove(g, c->slots[i], g->stack.data[first + i - 1].reg);
    if (op == OP_call_method)
        function = g->stack.data[first - 1], self = g->stack.data[first - 2];
    else if (op == OP_call_constructor)
        function = g->stack.data[first - 2], self = g->stack.data[first - 1];
    else
        function = g->stack.data[first - 1];
    RegisterID *evalScope = op == OP_eval ? BytecodeGenerator_takeEvalScope(g, function.name) : NULL;
    if (evalScope)
        self.reg = evalScope;
    if (self.reg)
        BytecodeGenerator_emitMove(g, c->slots[0], self.reg);
    else if (!c->hasThis)
        BytecodeGenerator_emitMove(g, c->slots[0], BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
    if (op == OP_call_method && HashMap_find(&g->pictures.asyncNexts, position)) {
        BytecodeGenerator_liftArguments(g, c);
        RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
        RegisterID_ref(function.reg);
        BytecodeGenerator_drop(g);
        BytecodeGenerator_drop(g);
        emit(g, op_async_iterator_next, R(dst), R(function.reg), R(c->slots[0]), R(g->generatorRegister), false, -R(c->slots[0]) + CallFrame_headerSizeInRegisters);
        BytecodeGenerator_push(g, name, dst);
        RegisterID_deref(function.reg);
        for (uint32_t i = 0; i < c->count; i++)
            RegisterID_deref(c->slots[i]);
        return;
    }
    if (call == op_construct && BytecodeGenerator_isSuper(g, &function))
        call = op_super_construct;
    RegisterID_ref(function.reg);
    for (uint32_t i = argc - 1 + (op == OP_call || op == OP_eval ? 1 : 2); i--;)
        BytecodeGenerator_drop(g);
    uint64_t *functionRegister = HashMap_find(&g->functionRegisters, position);
    if (functionRegister)
        RegisterID_deref((RegisterID *)(uintptr_t)*functionRegister);
    BytecodeGenerator_liftArguments(g, c);
    int32_t argv = -R(c->slots[0]) + CallFrame_headerSizeInRegisters;
    RegisterID *frame[CallFrame_headerSizeInRegisters];
    for (uint32_t i = 0; i < CallFrame_headerSizeInRegisters; i++)
        frame[i] = BytecodeGenerator_newTemporary(g);
    if (op == OP_eval) {
        RegisterID *dst = BytecodeGenerator_destination(g, name, function.reg);
        BytecodeGenerator_emitCallDirectEval(g, dst, function.reg, argc, argv, get_u16(g->fd->byte_code.buf + position + 3));
        RegisterID_deref(evalScope);
        BytecodeGenerator_push(g, name, dst);
    } else if (call == op_call && !StackPictures_info(&g->pictures, name)->useCount) {
        emit(g, op_call_ignore_result, R(function.reg), (int32_t)argc, argv);
        BytecodeGenerator_push(g, name, RegisterID_ref(function.reg));
    } else {
        if (call == op_call && BytecodeGenerator_isTailCall(g, position))
            call = op_tail_call;
        RegisterID *dst = BytecodeGenerator_destination(g, name, function.reg);
        emit(g, call, R(dst), R(function.reg), (int32_t)argc, argv);
        BytecodeGenerator_push(g, name, dst);
    }
    for (uint32_t i = CallFrame_headerSizeInRegisters; i--;)
        RegisterID_deref(frame[i]);
    RegisterID_deref(function.reg);
    for (uint32_t i = 0; i < c->count; i++)
        RegisterID_deref(c->slots[i]);
}

/// `this` that no function around an eval has: the eval was called by the code of a script, whose `this` is the global object. Functions of the eval may ask as well.
static void BytecodeGenerator_emitGlobalThis(BytecodeGenerator *g, uint32_t name)
{
    RegisterID *dst = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitMove(g, dst, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
    emit(g, op_to_this, R(dst), 0);
    BytecodeGenerator_push(g, name, dst);
}

/// The instruction with a table in place of all tests: beginSwitch().
static void BytecodeGenerator_beginSwitch(BytecodeGenerator *g, const GeneratorSwitch *w)
{
    bool isString = w->kind == GeneratorSwitch_String, isImmediate = w->kind == GeneratorSwitch_Immediate || w->kind == GeneratorSwitch_ImmediateList;
    uint32_t index = isString ? g->codeBlock.unlinkedStringSwitchJumpTables.size : g->codeBlock.unlinkedSwitchJumpTables.size;

    BytecodeGenerator_writeCompare(g, &Vector_last(&g->stack));
    Vector_for(&w->clauses, i)
        BytecodeGenerator_reach(g, w->clauses.data[i], false);
    BytecodeGenerator_reach(g, w->defaultLabel, false);
    if (isString)
        Vector_append(g->arena, &g->codeBlock.unlinkedStringSwitchJumpTables, (UnlinkedStringJumpTable){ 0 });
    else
        Vector_append(g->arena, &g->codeBlock.unlinkedSwitchJumpTables, (UnlinkedSimpleJumpTable){ 0 });
    uint32_t offset = emit(g, isString ? op_switch_string : isImmediate ? op_switch_imm : op_switch_char, (int32_t)index, R(Vector_last(&g->stack).reg));
    Vector_append(g->arena, &g->switchTables, (struct GeneratorSwitchTable){ offset, index, w });
    g->last.isValid = false;
}

/// Fills a table when all labels have a place: endSwitch(). Of two cases with the same value the first one counts.
static void BytecodeGenerator_endSwitch(BytecodeGenerator *g, const struct GeneratorSwitchTable *t)
{
    const GeneratorSwitch *w = t->source;
    uint32_t count = w->tests.size;
    int32_t defaultOffset = (int32_t)(g->labels[w->defaultLabel].location - t->offset);
    HashMap handled = { 0 };
    bool isNew;

    if (w->kind == GeneratorSwitch_String) {
        UnlinkedStringJumpTable *table = &g->codeBlock.unlinkedStringSwitchJumpTables.data[t->index];
        JSAtom *keys = Arena_allocate(g->arena, count * sizeof *keys);
        while (g->switchKeys.size <= t->index)
            Vector_append(g->arena, &g->switchKeys, NULL);
        g->switchKeys.data[t->index] = keys;
        *table = (UnlinkedStringJumpTable){ .defaultOffset = defaultOffset, .minLength = UINT32_MAX, .offsetTable = Arena_allocate(g->arena, count * sizeof *table->offsetTable) };
        for (uint32_t i = 0; i < count; i++) {
            int32_t first;
            JSAtom text = w->tests.data[i].text;
            uint32_t length = JSAtom_length(g->ctx, text, &first);
            HashMap_add(g->arena, &handled, text, 0, &isNew);
            if (!isNew)
                continue;
            keys[table->size] = text;
            table->offsetTable[table->size].branchOffset = (int32_t)(g->labels[w->clauses.data[w->tests.data[i].clause]].location - t->offset);
            table->offsetTable[table->size].indexInTable = table->size;
            table->size++;
            table->minLength = length < table->minLength ? length : table->minLength;
            table->maxLength = length > table->maxLength ? length : table->maxLength;
        }
        return;
    }
    bool isList = w->kind == GeneratorSwitch_ImmediateList || w->kind == GeneratorSwitch_CharacterList;
    int32_t low = INT32_MAX, high = INT32_MIN;
    for (uint32_t i = 0; i < count; i++) {
        low = w->tests.data[i].key < low ? w->tests.data[i].key : low;
        high = w->tests.data[i].key > high ? w->tests.data[i].key : high;
    }
    UnlinkedSimpleJumpTable *table = &g->codeBlock.unlinkedSwitchJumpTables.data[t->index];
    *table = (UnlinkedSimpleJumpTable){ .min = isList ? INT32_MAX : low, .defaultOffset = defaultOffset, .size = isList ? 0 : (uint32_t)(high - low) + 1, .isList = isList };
    table->branchOffsets = Arena_allocate(g->arena, (isList ? 2 * count : table->size) * sizeof *table->branchOffsets);
    for (uint32_t i = 0; i < count; i++) {
        int32_t key = w->tests.data[i].key, distance = (int32_t)(g->labels[w->clauses.data[w->tests.data[i].clause]].location - t->offset);
        HashMap_add(g->arena, &handled, (uint32_t)key, 0, &isNew);
        if (!isNew)
            continue;
        if (isList)
            table->branchOffsets[table->size++] = key, table->branchOffsets[table->size++] = distance;
        else
            table->branchOffsets[key - low] = distance;
    }
}

/// `try`: with a `finally` its two registers, and one for the value that a `catch` takes. NULL without `finally`.
static FinallyContext *BytecodeGenerator_beginTry(BytecodeGenerator *g, const GeneratorTry *t, RegisterID **thrownValue)
{
    FinallyContext *f = NULL;
    if (t->hasFinally) {
        GeneratorLabel *l = &g->labels[t->finallyLabel];
        f = Arena_allocate(g->arena, sizeof *f);
        *f = (FinallyContext){ .source = t, .returnedBy = ValueUse_None, .passedBy = ValueUse_None };
        if (t->isUsing) {
            f->thrownValue = BytecodeGenerator_newTemporary(g);
            BytecodeGenerator_emitMove(g, f->thrownValue, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
        }
        f->completionTypeRegister = BytecodeGenerator_newTemporary(g);
        f->completionValueRegister = BytecodeGenerator_newTemporary(g);
        BytecodeGenerator_emitMove(g, f->completionTypeRegister, BytecodeGenerator_addConstant(g, GeneratorConstant_Int, CompletionType_Normal));
        BytecodeGenerator_emitMove(g, f->completionValueRegister, BytecodeGenerator_addConstant(g, GeneratorConstant_Empty, 0));
        *HashMap_add(g->arena, &g->finallys, t->finallyLabel, 0, NULL) = g->finallyContexts.size;
        Vector_append(g->arena, &g->finallyContexts, f);
        l->joinRegisters = Arena_allocate(g->arena, (g->stack.size + 3) * sizeof *l->joinRegisters);
        l->joinRegisters[g->stack.size] = RegisterID_ref(f->completionValueRegister);
    }
    if (t->hasCatch) {
        uint32_t behindCatch = t->hasFinally ? t->finallyLabel : t->endLabel;
        *thrownValue = BytecodeGenerator_newTemporary(g);
        if (behindCatch != ValueUse_None)
            *HashMap_add(g->arena, &g->releases, behindCatch, 0, NULL) = (uintptr_t)*thrownValue;
    }
    return f;
}

/// The stack as the `finally` block finds it: the value of the completion and the place of its caller lie on it.
static void BytecodeGenerator_reachFinally(BytecodeGenerator *g, FinallyContext *f)
{
    Vector_append(g->arena, &g->stack, (StackEntry){ .reg = RegisterID_ref(f->completionValueRegister), .compare = StackEntry_noCompare });
    Vector_append(g->arena, &g->stack, (StackEntry){ .name = StackName_ReturnAddress | f->source->finallyLabel, .compare = StackEntry_noCompare });
    BytecodeGenerator_reach(g, f->source->finallyLabel, false);
    BytecodeGenerator_drop(g);
    BytecodeGenerator_drop(g);
}

/// The instruction `catch` of the parser: from here on errors go to `target`.
static void BytecodeGenerator_emitCatch(BytecodeGenerator *g, uint32_t name, uint32_t target, uint32_t position, uint32_t handler)
{
    const GeneratorTry *begun = StackPictures_tryIn(&g->pictures.tryOfStart, position), *rethrows = StackPictures_tryIn(&g->pictures.tryOfRethrowLabel, target);
    RegisterID *thrownValue = NULL;
    FinallyContext *f = begun ? BytecodeGenerator_beginTry(g, begun, &thrownValue) : rethrows ? BytecodeGenerator_finallyContext(g, rethrows->finallyLabel) : NULL;

    if (rethrows && !rethrows->hasFinally)
        HashMap_add(g->arena, &g->handlerOfName, name, handler, NULL);
    else if (rethrows) {
        BytecodeGenerator_reachFinally(g, f);
        f->finallyHandler = BytecodeGenerator_addHandler(g, name, (GeneratorHandler){ .label = rethrows->finallyLabel, .outer = handler, .line = rethrows->start, .type = Handler_Finally,
            .completionTypeRegister = f->completionTypeRegister, .exceptionRegister = R(f->completionValueRegister),
            .thrownValueRegister = f->thrownValue ? R(f->thrownValue) : 0, .keepsThrown = f->thrownValue });
    } else {
        GeneratorLabel *l = &g->labels[target];
        if (l->isReached)
            thrownValue = l->stack[g->pictures.labels[target].depth - 1].reg;
        else if (!thrownValue)
            thrownValue = BytecodeGenerator_newTemporary(g);
        uint32_t index = BytecodeGenerator_addHandler(g, name, (GeneratorHandler){ .label = target, .outer = handler, .line = position, .type = Handler_Catch,
            .completionTypeRegister = f ? f->completionTypeRegister : NULL, .thrownValueRegister = R(thrownValue) });
        if (f)
            f->catchHandler = index;
        Vector_append(g->arena, &g->stack, (StackEntry){ .reg = RegisterID_ref(thrownValue), .name = name + 1, .compare = StackEntry_noCompare });
        BytecodeGenerator_reach(g, target, false);
        BytecodeGenerator_drop(g);
    }
    Vector_append(g->arena, &g->stack, (StackEntry){ .name = name, .compare = StackEntry_noCompare });
}

static void BytecodeGenerator_nipCatch(BytecodeGenerator *g)
{
    uint32_t kept = g->stack.size - 1;
    StackEntry value = BytecodeGenerator_pop(g);
    while (g->stack.data[--kept].reg || !HashMap_find(&g->handlerOfName, g->stack.data[kept].name)) { }
    while (g->stack.size > kept)
        BytecodeGenerator_drop(g);
    Vector_append(g->arena, &g->stack, value);
}

/// Whether an instruction between two calls of `finally` blocks, or behind the last one, only moves values.
static bool FinallyWay_passes(int op) { return op == OP_drop || op == OP_undefined || op == OP_nip_catch || op == OP_source_loc || op == OP_source_range || op == OP_nop; }

/// What the parser wrote behind the call of a `finally` block at `position`.
static FinallyWay BytecodeGenerator_finallyWay(BytecodeGenerator *g, uint32_t position)
{
    const uint8_t *code = g->fd->byte_code.buf;
    const GeneratorTry *t = StackPictures_tryIn(&g->pictures.tryOfFinallyLabel, get_u32(code + position + 1)), *next;
    FinallyWay way = { 0 };

    Vector_append(g->arena, &way.gosubs, position);
    for (way.end = position + 5;; way.end += opcode_info[code[way.end]].size) {
        int op = code[way.end];
        if (FinallyWay_passes(op))
            continue;
        if (op == OP_gosub) {
            next = StackPictures_tryIn(&g->pictures.tryOfFinallyLabel, get_u32(code + way.end + 1));
            if (next->hasFinally)
                Vector_append(g->arena, &way.gosubs, way.end);
            continue;
        }
        way.kind = op == OP_return || op == OP_return_async ? FinallyWay_Return : op != OP_goto ? FinallyWay_Other : way.gosubs.size == 1 && get_u32(code + way.end + 1) == t->endLabel ? FinallyWay_Normal : FinallyWay_Jump;
        return way;
    }
}

/// The picture behind the instructions from `position` to `end`, which only move values.
static void BytecodeGenerator_followFinallyWay(BytecodeGenerator *g, uint32_t position, uint32_t end)
{
    const uint8_t *code = g->fd->byte_code.buf;
    for (; position < end; position += opcode_info[code[position]].size)
        switch (code[position]) {
        case OP_drop: BytecodeGenerator_drop(g); break;
        case OP_nip_catch: BytecodeGenerator_nipCatch(g); break;
        case OP_undefined:
            Vector_append(g->arena, &g->stack, (StackEntry){ .reg = RegisterID_ref(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)), .name = (position + 1) << 3, .compare = StackEntry_noCompare });
        }
}

/// A call of a `finally` block: the kind of the completion goes into its register, then to the block (emitJumpViaFinallyIfNeeded(), emitReturnViaFinallyIfNeeded()). Returns the label at which
/// the text goes on without a jump, or ValueUse_None. `goesOn`: the walk goes on behind the call.
static uint32_t BytecodeGenerator_callFinally(BytecodeGenerator *g, FinallyContext *f, uint32_t position, bool *goesOn)
{
    const uint8_t *code = g->fd->byte_code.buf;
    FinallyWay way = BytecodeGenerator_finallyWay(g, position);
    bool isInCatch = f->source->hasCatch && position > f->source->catchStart;
    StackEntry value = BytecodeGenerator_pop(g);
    int32_t completionType = CompletionType_Return;

    *goesOn = way.kind == FinallyWay_Other;
    if (way.kind == FinallyWay_Normal) {
        if (isInCatch)
            BytecodeGenerator_emitMove(g, f->completionTypeRegister, BytecodeGenerator_addConstant(g, GeneratorConstant_Int, CompletionType_Normal));
        RegisterID_deref(value.reg);
        BytecodeGenerator_reachFinally(g, f);
        if (isInCatch || !f->source->hasCatch)
            return f->source->finallyLabel;
        BytecodeGenerator_emitJump(g, &g->labels[f->source->finallyLabel]);
        return ValueUse_None;
    }
    if (way.kind != FinallyWay_Return) {
        FinallyContext *last = BytecodeGenerator_finallyContext(g, get_u32(code + Vector_last(&way.gosubs) + 1));
        completionType = (int32_t)g->codeBlock.writer.position + CompletionType_NumberOfTypes;
        if (*goesOn) {
            last = f;
            way.gosubs.size = 1;
        }
        Vector_append(g->arena, &last->jumps, (struct FinallyJump){ completionType, last == f ? position : Vector_last(&way.gosubs), *goesOn ? Arena_allocate(g->arena, sizeof(GeneratorLabel)) : NULL });
    }
    Vector_for(&way.gosubs, i) {
        FinallyContext *passed = BytecodeGenerator_finallyContext(g, get_u32(code + way.gosubs.data[i] + 1));
        if (way.kind == FinallyWay_Return)
            passed->returnedBy = way.gosubs.data[i];
        else {
            passed->numberOfBreaksOrContinues++;
            if (i + 1 < way.gosubs.size)
                passed->passedBy = way.gosubs.data[i];
        }
    }
    emit(g, op_mov, R(f->completionTypeRegister), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, completionType)));
    if (way.kind == FinallyWay_Return || (*goesOn && code[StackCode_skipPositions(g->fd, position + 5)] != OP_drop))
        BytecodeGenerator_emitMove(g, f->completionValueRegister, value.reg);
    RegisterID_deref(value.reg);
    BytecodeGenerator_reachFinally(g, f);
    BytecodeGenerator_emitJump(g, &g->labels[f->source->finallyLabel]);
    if (*goesOn) {
        BytecodeGenerator_bind(g, Vector_last(&f->jumps).continuation);
        Vector_append(g->arena, &g->stack, (StackEntry){ .reg = RegisterID_ref(f->completionValueRegister), .name = value.name, .compare = StackEntry_noCompare });
    }
    return ValueUse_None;
}

/// Where a `break` goes on behind the last `finally` block, the scope register is that of the target.
static void BytecodeGenerator_restoreScopeRegisterFor(BytecodeGenerator *g, uint32_t position)
{
    __typeof__(g->lexicalScopeStack) open = g->lexicalScopeStack;
    memset(&g->lexicalScopeStack, 0, sizeof g->lexicalScopeStack);
    for (uint32_t i = 0; i < g->outerScopeCount; i++)
        Vector_append(g->arena, &g->lexicalScopeStack, open.data[i]);
    for (uint32_t i = 0; i < g->scopeOrder.size; i++) {
        const GeneratorScope *s = &g->scopes[g->scopeOrder.data[i]];
        if (s->enter < position && position <= s->leave)
            Vector_append(g->arena, &g->lexicalScopeStack, g->scopeOrder.data[i]);
    }
    BytecodeGenerator_restoreScopeRegister(g);
    g->lexicalScopeStack = open;
}

/// `jstricteq` or `jnstricteq` of the completion type: emitEqualityOp() and the jump behind it, which become one.
static void BytecodeGenerator_emitCompletionJump(BytecodeGenerator *g, const FinallyContext *f, OpcodeID op, int32_t completionType, GeneratorLabel *label)
{
    BytecodeGenerator_recordJump(g, emit(g, op, R(f->completionTypeRegister), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, completionType)), 0), op, label);
}

/// From the block of `f` on into the next `finally` around it, as the call at `gosub` does.
static void BytecodeGenerator_passToOuterFinally(BytecodeGenerator *g, const FinallyContext *f, uint32_t gosub, bool isReturn)
{
    const uint8_t *code = g->fd->byte_code.buf;
    uint32_t next = BytecodeGenerator_finallyWay(g, gosub).gosubs.data[1];
    FinallyContext *outer = BytecodeGenerator_finallyContext(g, get_u32(code + next + 1));

    emit(g, op_mov, R(outer->completionTypeRegister), R(f->completionTypeRegister));
    if (isReturn)
        BytecodeGenerator_emitMove(g, outer->completionValueRegister, f->completionValueRegister);
    BytecodeGenerator_followFinallyWay(g, gosub + 5, next);
    BytecodeGenerator_drop(g);
    BytecodeGenerator_reachFinally(g, outer);
    BytecodeGenerator_emitJump(g, &g->labels[outer->source->finallyLabel]);
}

static uint32_t BytecodeGenerator_emitWay(BytecodeGenerator *g, uint32_t position, uint32_t entered);
#include "jsc/bytecompiler/BytecodeGeneratorForms.c"
#include "jsc/bytecompiler/BytecodeGeneratorSuspend.c"
#include "jsc/bytecompiler/BytecodeGeneratorUsing.c"

/// Behind the `finally` block: back to where the completion says, after emitFinallyCompletion(). The place of the caller, which the parser's `ret` takes, lies on the stack.
static void BytecodeGenerator_emitFinallyCompletion(BytecodeGenerator *g, FinallyContext *f)
{
    const uint8_t *code = g->fd->byte_code.buf;
    bool hasEnd = f->source->endLabel != ValueUse_None;
    GeneratorLabel *normalCompletionLabel = hasEnd ? &g->labels[f->source->endLabel] : Arena_allocate(g->arena, sizeof *normalCompletionLabel);
    uint32_t depth = g->stack.size - 1;
    StackEntry before[depth + 1];

    BytecodeGenerator_drop(g);
    memcpy(before, g->stack.data, depth * sizeof *before);
    BytecodeGenerator_drop(g);
    if (hasEnd)
        BytecodeGenerator_reach(g, f->source->endLabel, false);
#define BytecodeGenerator_pictureAgain() \
    do { \
        g->stack.size = 0; \
        for (uint32_t k = 0; k < depth; k++) { \
            Vector_append(g->arena, &g->stack, before[k]); \
            RegisterID_ref(before[k].reg); \
        } \
    } while (0)
    if (f->numberOfBreaksOrContinues || f->returnedBy != ValueUse_None) {
        BytecodeGenerator_emitCompletionJump(g, f, op_jstricteq, CompletionType_Normal, normalCompletionLabel);
        Vector_for(&f->jumps, i) {
            const struct FinallyJump *jump = &f->jumps.data[i];
            GeneratorLabel *nextLabel = Arena_allocate(g->arena, sizeof *nextLabel);
            BytecodeGenerator_emitCompletionJump(g, f, op_jnstricteq, jump->jumpID, nextLabel);
            if (jump->continuation) {
                BytecodeGenerator_restoreScopeRegisterFor(g, jump->gosub);
                emit(g, op_mov, R(f->completionTypeRegister), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, CompletionType_Normal)));
                BytecodeGenerator_emitJump(g, jump->continuation);
            } else {
                uint32_t end = BytecodeGenerator_finallyWay(g, jump->gosub).end, target = StackPictures_target(&g->pictures, get_u32(code + end + 1), end);
                BytecodeGenerator_restoreScopeRegisterFor(g, g->pictures.labels[target].position);
                emit(g, op_mov, R(f->completionTypeRegister), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, CompletionType_Normal)));
                BytecodeGenerator_pictureAgain();
                BytecodeGenerator_followFinallyWay(g, jump->gosub + 5, end);
                BytecodeGenerator_reach(g, target, false);
                BytecodeGenerator_emitJump(g, &g->labels[target]);
            }
            BytecodeGenerator_bind(g, nextLabel);
        }
        if (f->returnedBy != ValueUse_None) {
            GeneratorLabel *isNotReturnLabel = Arena_allocate(g->arena, sizeof *isNotReturnLabel);
            FinallyWay way = BytecodeGenerator_finallyWay(g, f->returnedBy);
            BytecodeGenerator_emitCompletionJump(g, f, op_jnstricteq, CompletionType_Return, isNotReturnLabel);
            BytecodeGenerator_pictureAgain();
            if (way.gosubs.size > 1)
                BytecodeGenerator_passToOuterFinally(g, f, f->returnedBy, true);
            else
                BytecodeGenerator_emitReturn(g, f->completionValueRegister);
            BytecodeGenerator_bind(g, isNotReturnLabel);
        }
        if (f->numberOfBreaksOrContinues > f->jumps.size) {
            GeneratorLabel *isThrowOrNormalLabel = Arena_allocate(g->arena, sizeof *isThrowOrNormalLabel);
            BytecodeGenerator_emitCompletionJump(g, f, op_jbeloweq, CompletionType_Throw, isThrowOrNormalLabel);
            BytecodeGenerator_pictureAgain();
            BytecodeGenerator_passToOuterFinally(g, f, f->passedBy, false);
            BytecodeGenerator_bind(g, isThrowOrNormalLabel);
        }
    }
#undef BytecodeGenerator_pictureAgain
    BytecodeGenerator_emitCompletionJump(g, f, op_jnstricteq, CompletionType_Throw, normalCompletionLabel);
    emit(g, op_throw, R(f->completionValueRegister));
    RegisterID_deref(f->completionTypeRegister);
    RegisterID_deref(f->completionValueRegister);
    if (!hasEnd) {
        BytecodeGenerator_bind(g, normalCompletionLabel);
        g->deadEnd = normalCompletionLabel->location;
    }
}

/// ErrorTypeWithExtension of runtime/ErrorType.h, as far as the parser's own errors need it.
enum { StaticError_ReferenceError = 3, StaticError_SyntaxError = 4, StaticError_TypeError = 5 };

/// An error that the parser knew: the kind of JavaScriptCore and the text that quickjs-ng gives it.
static void BytecodeGenerator_emitThrowStaticError(BytecodeGenerator *g, JSAtom name, uint8_t kind)
{
    static const struct { uint8_t type; const char *text; } errors[] = {
        [0] = { StaticError_TypeError, "Attempted to assign to readonly property." }, [1] = { StaticError_SyntaxError, "Can't create duplicate variable: '%s'" }, [2] = { StaticError_ReferenceError, "Cannot access '%s' before initialization." },
        [3] = { StaticError_ReferenceError, "unsupported reference to 'super'" }, [4] = { StaticError_TypeError, "iterator does not have a throw method" },
        [5] = { StaticError_TypeError, "Trying to access an undefined private getter" }, [6] = { StaticError_TypeError, "Trying to access an undefined private setter" }, [7] = { StaticError_ReferenceError, "%s" },
    };
    char spelling[ATOM_GET_STR_BUF_SIZE], message[ATOM_GET_STR_BUF_SIZE + 64];
    if (kind >= sizeof errors / sizeof *errors)
        abort();
    snprintf(message, sizeof message, errors[kind].text, JS_AtomGetStr(g->ctx, spelling, sizeof spelling, name));
    JSAtom text = JS_NewAtom(g->ctx, message);
    if (text == JS_ATOM_NULL)
        crashBecauseMemoryIsExhausted("the message of an error");
    Vector_append(g->arena, &g->ownedNames, text);
    emit(g, op_throw_static_error, R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, (int32_t)text)), errors[kind].type);
}

/// From one place until the way ends. Returns the label at which the text goes on without a jump, or ValueUse_None.
static uint32_t BytecodeGenerator_emitWay(BytecodeGenerator *g, uint32_t position, uint32_t entered)
{
    const uint8_t *code = g->fd->byte_code.buf;
    StackPictures *p = &g->pictures;
    int before[4] = { 0 };

    for (uint32_t begin = position;;) {
        if (g->part == GeneratorPart_Wrapper && position >= g->parts->split) {
            BytecodeGenerator_emitWrapperEnd(g);
            return ValueUse_None;
        }
        uint64_t *split = StackPictures_splitAt(p, position, position == begin, entered), *thread, *table;
        int op = code[position];
        const JSOpCode *info = op == OP_is_undefined ? &short_opcode_info(op) : &opcode_info[op];
        const uint8_t *operands = code + position + 1;
        uint32_t name = (position + 1) << 3, next = position + info->size, start = g->codeBlock.writer.position, handler, index = 0, clause;
        const char *shuffle = StackShuffle_for(op);
        RegisterID *r, *dst;
        OpcodeID instruction;
        StackEntry a, b, c;
        uint32_t behindDeclarations = BytecodeGenerator_emitDeclarations(g, position);
        if (behindDeclarations != position) {
            BytecodeGenerator_cover(g, start, BytecodeGenerator_currentHandler(g, 0));
            position = behindDeclarations;
            continue;
        }

        if (!split && op == OP_label && HashMap_find(&p->hints, position))
            BytecodeGenerator_emitLoopHint(g);
        if (!split)
            BytecodeGenerator_emitScopeMarks(g, position);
        if (!split && op == OP_label && StackPictures_isPassed(p, get_u32(operands))) {
            Vector_for(&g->stack, i)
                g->stack.data[i].name = p->labels[get_u32(operands)].names[i];
            position = next;
            continue;
        }
        if (split || op == OP_label) {
            uint32_t label = split ? *split : get_u32(operands);
            handler = BytecodeGenerator_currentHandler(g, 0);
            Vector_for(&g->stack, i)
                BytecodeGenerator_writeCompare(g, &g->stack.data[i]);
            BytecodeGenerator_reach(g, label, false);
            BytecodeGenerator_cover(g, start, handler);
            return label;
        }
        g->position = position;
        if ((table = HashMap_find(&p->switchTables, position))) {
            handler = BytecodeGenerator_currentHandler(g, 0);
            BytecodeGenerator_beginSwitch(g, p->switches.data[*table]);
            BytecodeGenerator_cover(g, start, handler);
            return ValueUse_None;
        }
        if ((table = HashMap_find(&p->switchChains, position)) && !p->switches.data[*table]->isPure && g->stack.size && !Vector_last(&g->stack).reg->isTemporary) {
            StackEntry *value = &Vector_last(&g->stack);
            dst = BytecodeGenerator_newTemporary(g);
            BytecodeGenerator_emitMove(g, dst, value->reg);
            RegisterID_deref(value->reg);
            value->reg = dst;
        }
        if (HashMap_find(&p->hints, position))
            BytecodeGenerator_emitLoopHint(g);
        uint64_t *begun = HashMap_find(&g->firstValueStart, position);
        for (uint32_t i = begun ? *begun : UINT32_MAX; i < g->valueStarts.size && g->valueStarts.data[i].start == position; i++)
            BytecodeGenerator_beginValue(g, g->valueStarts.data[i].name, g->valueStarts.data[i].isAssignment);
        BytecodeGenerator_enterRange(g, op, operands);
        start = g->codeBlock.writer.position;
        handler = BytecodeGenerator_currentHandler(g, op == OP_iterator_close ? 3 : op == OP_for_of_next ? 3 + operands[0] : 0);
        if (op == OP_dup && (thread = HashMap_find(&p->threads, position))) {
            uint32_t jump = StackCode_skipPositions(g->fd, position + 1);
            BytecodeGenerator_branch(g, *thread, code[jump] == OP_if_true);
            BytecodeGenerator_cover(g, start, handler);
            position = StackCode_skipPositions(g->fd, jump + 5) + 1;
            continue;
        }
        if (info->fmt == OP_FMT_loc || info->fmt == OP_FMT_arg || info->fmt == OP_FMT_var_ref)
            index = get_u16(operands);
        if (op != OP_lnot && op != OP_if_true && op != OP_if_false && op != OP_drop && g->stack.size)
            BytecodeGenerator_writeCompare(g, &Vector_last(&g->stack));
        NameAccess access;
        if (StackCode_nameAccess(g->fd, position, &access)) {
            BytecodeGenerator_emitNameAccess(g, &access);
            BytecodeGenerator_cover(g, start, handler);
            memmove(before + 1, before, sizeof before - sizeof *before);
            before[0] = access.op;
            position = access.end;
            continue;
        }
        if (BytecodeGenerator_emitPrivateMethod(g, op, position, index) || BytecodeGenerator_emitRowStep(g, op, operands, position) || BytecodeGenerator_emitExcludedName(g, op, operands, position)) {
            BytecodeGenerator_cover(g, start, handler);
            position = next;
            continue;
        }
        g->coverStart = start;
        g->coverHandler = handler;
        FormResult written = BytecodeGenerator_emitSuspendForm(g, op, position, &index);
        switch (written != Form_IsNotKnown ? written : BytecodeGenerator_emitForm(g, op, operands, position, &index)) {
        case Form_GoesTo:
            BytecodeGenerator_cover(g, start, handler);
            position = index;
            continue;
        case Form_FollowsLabel:
            BytecodeGenerator_cover(g, start, handler);
            return index;
        case Form_GoesOn:
            BytecodeGenerator_cover(g, start, handler);
            position = next;
            continue;
        case Form_IsNotKnown:
            break;
        }
        if (shuffle) {
            StackEntry moved[5];
            uint32_t taken = shuffle[0] - '0';
            memcpy(moved, &g->stack.data[g->stack.size - taken], taken * sizeof *moved);
            g->stack.size -= taken;
            for (const char *s = shuffle + 1; *s; s++) {
                RegisterID_ref(moved[*s - 'a'].reg);
                Vector_append(g->arena, &g->stack, moved[*s - 'a']);
            }
            for (uint32_t i = 0; i < taken; i++)
                RegisterID_deref(moved[i].reg);
        } else if ((r = BytecodeGenerator_constantFor(g, op, operands))) {
            BytecodeGenerator_pushRegister(g, name, r, false);
        } else if ((instruction = OpcodeID_forArithmetic(op)) != numOpcodeIDs) {
            b = BytecodeGenerator_pop(g);
            a = BytecodeGenerator_pop(g);
            dst = BytecodeGenerator_destination(g, name, StackPictures_info(p, name)->isReadModify ? b.reg : a.reg);
            if (instruction == op_mod || instruction == op_pow || instruction == op_urshift || instruction == op_lshift || instruction == op_rshift)
                emit(g, instruction, R(dst), R(a.reg), R(b.reg));
            else
                emit(g, instruction, R(dst), R(a.reg), R(b.reg), 126 | 126 << 8);
            if (instruction == op_urshift)
                emit(g, op_unsigned, R(dst), R(dst));
            BytecodeGenerator_push(g, name, dst);
            RegisterID_deref(a.reg);
            RegisterID_deref(b.reg);
        } else if ((instruction = OpcodeID_forCompare(op)) != numOpcodeIDs) {
            RegisterID *null = BytecodeGenerator_addConstant(g, GeneratorConstant_Null, 0);
            b = op == OP_is_undefined_or_null ? (StackEntry){ 0 } : BytecodeGenerator_pop(g);
            a = BytecodeGenerator_pop(g);
            if ((op == OP_eq || op == OP_neq) && (a.reg == null || b.reg == null)) {
                if (b.reg != null)
                    a.reg = b.reg;
                b.reg = NULL;
                instruction = op == OP_eq ? op_eq_null : op_neq_null;
            }
            if (op == OP_strict_eq && StackPictures_isSwitchTest(p, StackCode_skipPositions(g->fd, next), &clause)) {
                StackEntry value = a;
                a = b;
                b = value;
            }
            Vector_append(g->arena, &g->stack, (StackEntry){ .reg = a.reg, .rhs = b.reg, .name = name, .compare = instruction });
            if (!BytecodeGenerator_canFuse(g, next)) {
                StackEntry written = Vector_takeLast(&g->stack);
                BytecodeGenerator_writeCompare(g, &written);
                BytecodeGenerator_push(g, name, written.reg);
            }
        } else
            switch (op) {
            case OP_check_brand: case OP_close_loc: case OP_source_loc: case OP_source_range: case OP_nop: case OP_name_field:
                if (op == OP_source_loc)
                    g->line = get_u32(operands), g->column = get_u32(operands + 4);
                position = next;
                continue;
            case OP_drop:
                BytecodeGenerator_drop(g);
                break;
            case OP_lnot:
                if (BytecodeGenerator_canFuse(g, next)) {
                    Vector_last(&g->stack).isNegated ^= true;
                    Vector_last(&g->stack).name = name;
                    break;
                }
                a = BytecodeGenerator_pop(g);
                dst = BytecodeGenerator_destination(g, name, NULL);
                emit(g, op_not, R(dst), R(a.reg));
                BytecodeGenerator_push(g, name, dst);
                RegisterID_deref(a.reg);
                break;
            case OP_plus: case OP_neg: case OP_not: case OP_typeof: case OP_to_propkey:
                a = BytecodeGenerator_pop(g);
                dst = BytecodeGenerator_destination(g, name, NULL);
                if (op == OP_neg)
                    emit(g, op_negate, R(dst), R(a.reg), 126);
                else
                    emit(g, op == OP_plus ? op_to_number : op == OP_not ? op_bitnot : op == OP_typeof ? op_typeof : op_to_property_key, R(dst), R(a.reg));
                BytecodeGenerator_push(g, name, dst);
                RegisterID_deref(a.reg);
                break;
            case OP_inc: case OP_dec: case OP_post_inc: case OP_post_dec: {
                uint32_t behind, isPostfix = op == OP_post_inc || op == OP_post_dec;
                bool isOldUsed = isPostfix && StackPictures_info(p, name)->useCount;
                RegisterID *source = NULL;
                RegisterID *variable = BytecodeGenerator_assignedVariable(g, next, &behind);
                instruction = op == OP_inc || op == OP_post_inc ? op_inc : op_dec;
                a = BytecodeGenerator_pop(g);
                dst = NULL;
                if (variable == a.reg && !isOldUsed && StackPictures_info(p, name + isPostfix)->useCount == 1) {
                    if (BytecodeGenerator_isWanted(g, variable))
                        g->wrongOrders++;
                    dst = RegisterID_ref(variable);
                } else {
                    if (isOldUsed) {
                        dst = BytecodeGenerator_destination(g, name, NULL);
                        emit(g, op_to_numeric, R(dst), R(a.reg));
                        BytecodeGenerator_push(g, name, dst);
                        source = a.reg;
                        a.reg = RegisterID_ref(dst);
                    }
                    dst = BytecodeGenerator_destination(g, name + isPostfix, source && source->refCount == 1 ? source : a.reg);
                    RegisterID_deref(source);
                    BytecodeGenerator_emitMove(g, dst, a.reg);
                }
                emit(g, instruction, R(dst));
                if (isPostfix && !isOldUsed)
                    BytecodeGenerator_push(g, name, RegisterID_ref(dst));
                BytecodeGenerator_push(g, name + isPostfix, dst);
                RegisterID_deref(a.reg);
                break;
            }
            case OP_get_field: case OP_get_field2: case OP_get_length:
                a = op == OP_get_field2 ? Vector_last(&g->stack) : BytecodeGenerator_pop(g);
                dst = BytecodeGenerator_destination(g, name + (op == OP_get_field2), NULL);
                if (g->argumentsLengthOnly && !a.reg && op != OP_get_field2)
                    emit(g, op_argument_count, R(dst));
                else if (op == OP_get_length || get_u32(operands) == JS_ATOM_length)
                    emit(g, op_get_length, R(dst), R(a.reg));
                else
                    BytecodeGenerator_emitGetNamed(g, dst, a.reg, get_u32(operands));
                BytecodeGenerator_push(g, name + (op == OP_get_field2), dst);
                if (op != OP_get_field2)
                    RegisterID_deref(a.reg);
                break;
            case OP_get_array_el: case OP_get_array_el2: case OP_delete: case OP_in: case OP_instanceof:
                b = BytecodeGenerator_pop(g);
                a = op == OP_get_array_el2 ? Vector_last(&g->stack) : BytecodeGenerator_pop(g);
                dst = BytecodeGenerator_destination(g, name + (op == OP_get_array_el2), NULL);
                if (op == OP_instanceof) {
                    RegisterID *found = BytecodeGenerator_newTemporary(g);
                    emit(g, op_instanceof, R(dst), R(a.reg), R(b.reg), R(found));
                    RegisterID_deref(found);
                } else if (op == OP_in)
                    BytecodeGenerator_emitInByVal(g, dst, a.reg, b.reg);
                else if (op == OP_delete)
                    emit(g, op_del_by_val, R(dst), R(a.reg), R(b.reg), g->fd->is_strict_mode);
                else
                    BytecodeGenerator_emitGetByVal(g, dst, a.reg, b.reg);
                BytecodeGenerator_push(g, name + (op == OP_get_array_el2), dst);
                if (op != OP_get_array_el2)
                    RegisterID_deref(a.reg);
                RegisterID_deref(b.reg);
                break;
            case OP_put_field: case OP_define_field:
                b = BytecodeGenerator_pop(g);
                a = op == OP_put_field ? BytecodeGenerator_pop(g) : Vector_last(&g->stack);
                BytecodeGenerator_emitPutNamed(g, a.reg, get_u32(operands), b.reg, op == OP_define_field);
                if (op == OP_put_field)
                    RegisterID_deref(a.reg);
                RegisterID_deref(b.reg);
                break;
            case OP_put_array_el:
                c = BytecodeGenerator_pop(g);
                b = BytecodeGenerator_pop(g);
                a = BytecodeGenerator_pop(g);
                BytecodeGenerator_emitPutByVal(g, a.reg, b.reg, c.reg);
                RegisterID_deref(a.reg);
                RegisterID_deref(b.reg);
                RegisterID_deref(c.reg);
                break;
            case OP_object:
                dst = BytecodeGenerator_destination(g, name, NULL);
                emit(g, op_new_object, R(dst), 0);
                BytecodeGenerator_push(g, name, dst);
                break;
            case OP_make_object: {
                uint32_t count = get_u16(operands);
                if (!HashMap_find(&g->objects, position))
                    BytecodeGenerator_beginObject(g, position, NULL, g->stack.size - count);
                if (g->objectRows.data[*HashMap_find(&g->objects, position)].depth != g->stack.size - count) {
                    g->isStopped = true;
                    g->unwritten = op;
                    return ValueUse_None;
                }
                BytecodeGenerator_putIntoObject(g, position, count);
                while (count--)
                    BytecodeGenerator_drop(g);
                dst = g->objectRows.data[*HashMap_find(&g->objects, position)].reg;
                BytecodeGenerator_pushRegister(g, name, dst, false);
                RegisterID_deref(dst);
                HashMap_remove(&g->objects, position);
                break;
            }
            case OP_array_from: {
                uint32_t count = get_u16(operands), first = g->stack.size - count;
                RegisterID *element = count ? RegisterID_ref(g->stack.data[first].reg) : NULL;
                bool isRow = true;
                for (uint32_t i = 0; i < count; i++)
                    isRow &= g->stack.data[first + i].reg->isTemporary && R(g->stack.data[first + i].reg) == R(element) - (int32_t)i;
                if (!isRow) {
                    RegisterID *elements[count];
                    RegisterID_deref(element);
                    for (uint32_t i = 0; i < count; i++)
                        elements[i] = BytecodeGenerator_newTemporary(g);
                    for (uint32_t i = 0; i < count; i++)
                        emit(g, op_mov, R(elements[i]), R(g->stack.data[first + i].reg));
                    for (uint32_t i = 1; i < count; i++)
                        RegisterID_deref(elements[i]);
                    element = elements[0];
                }
                for (uint32_t i = 0; i < count; i++)
                    BytecodeGenerator_drop(g);
                dst = BytecodeGenerator_destination(g, name, element);
                emit(g, op_new_array, R(dst), count ? R(element) : 0, count, 0);
                RegisterID_deref(element);
                BytecodeGenerator_push(g, name, dst);
                break;
            }
            case OP_fclosure:
                dst = BytecodeGenerator_destination(g, name, NULL);
                emit(g, op_new_func_exp, R(dst), R(&g->scopeRegister), get_u32(operands));
                BytecodeGenerator_push(g, name, dst);
                break;
            case OP_call: case OP_call_method: case OP_call_constructor: case OP_eval:
                BytecodeGenerator_emitCall(g, op, name, position);
                break;
            case OP_get_loc_check: case OP_get_loc: {
                bool isChecked = op == OP_get_loc_check && !(p->initialized[index / 64] >> index % 64 & 1);
                JSAtom atom = g->fd->vars[index].var_name;
                if (g->argumentsLengthOnly && (int)index == g->argumentsVar) {
                    BytecodeGenerator_pushNothing(g, name);
                    break;
                }
                if (!g->variables[index]) {
                    BytecodeGenerator_getFromScope(g, name, ResolvedVariable_Local, index, atom, isChecked);
                    break;
                }
                if (isChecked)
                    emit(g, op_check_tdz, R(g->variables[index]), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, atom)));
                BytecodeGenerator_getVariable(g, name, g->variables[index], next);
                break;
            }
            case OP_put_loc: case OP_set_loc: case OP_put_loc_check: case OP_put_loc_check_init: {
                bool isChecked = op == OP_put_loc_check && !(p->initialized[index / 64] >> index % 64 & 1);
                JSAtom atom = g->fd->vars[index].var_name;
                a = BytecodeGenerator_pop(g);
                if (atom == JS_ATOM__with_) {
                    BytecodeGenerator_pushWithScope(g, index, a.reg);
                    RegisterID_deref(a.reg);
                    break;
                }
                if (op == OP_put_loc_check_init)
                    BytecodeGenerator_emitThisIsEmpty(g, ResolvedVariable_Local, index, name + 7);
                if (!g->variables[index])
                    BytecodeGenerator_putToScope(g, &a, ResolvedVariable_Local, index, atom, isChecked);
                else {
                    if (isChecked)
                        emit(g, op_check_tdz, R(g->variables[index]), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, atom)));
                    if (op == OP_set_loc)
                        BytecodeGenerator_emitMove(g, g->variables[index], a.reg);
                    else
                        BytecodeGenerator_assign(g, g->variables[index], &a);
                }
                p->initialized[index / 64] |= UINT64_C(1) << index % 64;
                if (op == OP_set_loc)
                    Vector_append(g->arena, &g->stack, a);
                else
                    RegisterID_deref(a.reg);
                break;
            }
            case OP_set_loc_uninitialized: {
                index = StackPictures_uninitializedVariable(&g->pictures, position);
                RegisterID *empty = BytecodeGenerator_addConstant(g, GeneratorConstant_Empty, 0);
                p->initialized[index / 64] &= ~(UINT64_C(1) << index % 64);
                if (g->variables[index])
                    BytecodeGenerator_emitMove(g, g->variables[index], empty);
                break;
            }
            case OP_get_arg:
                if (BytecodeGenerator_isParameterInScope(g, index))
                    BytecodeGenerator_getFromScope(g, name, ResolvedVariable_Argument, index, g->fd->args[index].var_name, false);
                else
                    BytecodeGenerator_getVariable(g, name, &g->parameters[index], next);
                break;
            case OP_put_arg: case OP_set_arg:
                a = BytecodeGenerator_pop(g);
                if (BytecodeGenerator_isParameterInScope(g, index))
                    BytecodeGenerator_putToScope(g, &a, ResolvedVariable_Argument, index, g->fd->args[index].var_name, false);
                else if (op == OP_set_arg)
                    BytecodeGenerator_emitMove(g, &g->parameters[index], a.reg);
                else
                    BytecodeGenerator_assign(g, &g->parameters[index], &a);
                if (op == OP_set_arg)
                    Vector_append(g->arena, &g->stack, a);
                else
                    RegisterID_deref(a.reg);
                break;
            case OP_get_var_ref: case OP_get_var_ref_check:
                BytecodeGenerator_getFromScope(g, name, ResolvedVariable_Closure, index, g->fd->closure_var[index].var_name, op == OP_get_var_ref_check);
                break;
            case OP_put_var_ref: case OP_put_var_ref_check: case OP_put_var_ref_check_init: case OP_set_var_ref: {
                JSAtom atom = g->fd->closure_var[index].var_name;
                a = BytecodeGenerator_pop(g);
                if (op == OP_put_var_ref_check_init)
                    BytecodeGenerator_emitThisIsEmpty(g, ResolvedVariable_Closure, index, name + 7);
                BytecodeGenerator_putToScope(g, &a, ResolvedVariable_Closure, index, atom, op == OP_put_var_ref_check);
                if (op == OP_set_var_ref)
                    Vector_append(g->arena, &g->stack, a);
                else
                    RegisterID_deref(a.reg);
                break;
            }
            case OP_get_var: case OP_get_var_undef:
                if (get_u32(operands) == JS_ATOM_this) {
                    BytecodeGenerator_emitGlobalThis(g, name);
                    break;
                }
                BytecodeGenerator_getFromScope(g, name, op == OP_get_var ? ResolvedVariable_Global : ResolvedVariable_GlobalOrUndefined, 0, get_u32(operands), false);
                break;
            case OP_put_var:
                a = BytecodeGenerator_pop(g);
                BytecodeGenerator_putToScope(g, &a, ResolvedVariable_Global, 0, get_u32(operands), false);
                RegisterID_deref(a.reg);
                break;
            case OP_catch:
                BytecodeGenerator_emitCatch(g, name, get_u32(operands), position, handler);
                break;
            case OP_nip_catch:
                BytecodeGenerator_nipCatch(g);
                break;
            case OP_gosub: {
                const GeneratorTry *tried = StackPictures_tryIn(&p->tryOfFinallyLabel, get_u32(operands));
                FinallyContext *f = BytecodeGenerator_finallyContext(g, get_u32(operands));
                bool goesOn;
                if (tried && !tried->hasFinally)
                    break;
                if (!f) {
                    g->isStopped = true;
                    g->unwritten = op;
                    return ValueUse_None;
                }
                uint32_t follows = BytecodeGenerator_callFinally(g, f, position, &goesOn);
                BytecodeGenerator_cover(g, start, tried->hasCatch && position < tried->catchStart ? f->catchHandler : f->finallyHandler);
                if (!goesOn)
                    return follows;
                position = next;
                continue;
            }
            case OP_ret:
                BytecodeGenerator_emitFinallyCompletion(g, BytecodeGenerator_finallyContext(g, Vector_last(&g->stack).name & ~StackName_ReturnAddress));
                BytecodeGenerator_cover(g, start, handler);
                return ValueUse_None;
            case OP_keep_thrown:
                break;
            case OP_goto: {
                uint32_t target = StackPictures_target(p, get_u32(operands), position);
                BytecodeGenerator_reach(g, target, false);
                if (!g->labels[target].isBound) {
                    BytecodeGenerator_cover(g, start, handler);
                    return target;
                }
                BytecodeGenerator_emitJump(g, &g->labels[target]);
                BytecodeGenerator_cover(g, start, handler);
                return ValueUse_None;
            }
            case OP_if_true: case OP_if_false:
                if (op == OP_if_true && before[0] == OP_strict_eq && before[1] == OP_undefined && before[2] == OP_dup && before[3] == OP_undefined) {
                    BytecodeGenerator_drop(g);
                    BytecodeGenerator_reach(g, get_u32(operands), false);
                    BytecodeGenerator_cover(g, start, handler);
                    return get_u32(operands);
                }
                if (StackPictures_isSwitchTest(p, position, &clause)) {
                    BytecodeGenerator_branch(g, clause, true);
                    if (op == OP_if_true)
                        break;
                    BytecodeGenerator_reach(g, get_u32(operands), false);
                    BytecodeGenerator_cover(g, start, handler);
                    return get_u32(operands);
                }
                if (g->repeated && next == g->repeated->testEnd) {
                    BytecodeGenerator_branch(g, g->repeated->bodyLabel, true);
                    BytecodeGenerator_reach(g, g->repeated->breakLabel, false);
                    BytecodeGenerator_cover(g, start, handler);
                    return g->repeated->breakLabel;
                }
                BytecodeGenerator_branch(g, get_u32(operands), op == OP_if_true);
                break;
            case OP_return:
                a = BytecodeGenerator_pop(g);
                emit(g, op_ret, R(a.reg));
                BytecodeGenerator_cover(g, start, handler);
                return ValueUse_None;
            case OP_return_undef:
                emit(g, op_ret, R(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)));
                return ValueUse_None;
            case OP_throw:
                a = BytecodeGenerator_pop(g);
                emit(g, op_throw, R(a.reg));
                BytecodeGenerator_cover(g, start, handler);
                return ValueUse_None;
            case OP_throw_error:
                if (StackCode_isLeftToExecuteEval(g->fd, position))
                    break;
                BytecodeGenerator_emitThrowStaticError(g, get_u32(operands), operands[4]);
                BytecodeGenerator_cover(g, start, handler);
                return ValueUse_None;
            default:
                if (BytecodeGenerator_emitNameInstruction(g, op, operands)) {
                    if (op == OP_return_async) {
                        BytecodeGenerator_cover(g, start, handler);
                        return ValueUse_None;
                    }
                    break;
                }
                if (!g->emitStandIn || !g->emitStandIn(g, op, operands, position)) {
                    g->isStopped = true;
                    g->unwritten = op;
                    return ValueUse_None;
                }
                if (op == OP_return_async) {
                    BytecodeGenerator_cover(g, start, handler);
                    return ValueUse_None;
                }
            }
        BytecodeGenerator_noteForInAssignment(g, position, op, index);
        BytecodeGenerator_cover(g, start, handler);
        memmove(before + 1, before, sizeof before - sizeof *before);
        before[0] = op;
        position = next;
    }
}

/// Of the labels that were reached and have no text yet the one that stands first, or ValueUse_None.
static uint32_t BytecodeGenerator_nextLabel(const BytecodeGenerator *g, uint32_t from, uint32_t to)
{
    uint32_t label = ValueUse_None;
    for (uint32_t i = 0; i < g->pictures.labelCount; i++) {
        const StackPicture *l = &g->pictures.labels[i];
        if (g->labels[i].isReached && !g->labels[i].isBound && l->position >= from && l->position < to && (label == ValueUse_None || l->order < g->pictures.labels[label].order))
            label = i;
    }
    return label;
}

/// The test of a loop behind its body. The walk goes over it once more, with labels and calls of its own; those of the first time are bound already and are put aside for the jumps to them.
static uint32_t BytecodeGenerator_emitTestAgain(BytecodeGenerator *g, const GeneratorLoop *loop)
{
    StackPictures *p = &g->pictures;
    uint32_t follows, first = g->labels[loop->testLabel].location, behind = ValueUse_None;

    for (uint32_t i = 0; i < p->labelCount; i++) {
        if (p->labels[i].position <= loop->test || p->labels[i].position >= loop->testEnd || !g->labels[i].isReached)
            continue;
        GeneratorLabel *old = Arena_allocate(g->arena, sizeof *old);
        *old = g->labels[i];
        for (uint32_t k = g->jumps.size; k-- && g->jumps.data[k].offset >= first;)
            if (g->jumps.data[k].label == &g->labels[i])
                g->jumps.data[k].label = old;
        g->labels[i] = (GeneratorLabel){ 0 };
    }
    for (uint32_t i = g->calls.size; i--;)
        if (g->calls.entries[i].key >= loop->test && g->calls.entries[i].key < loop->testEnd)
            HashMap_remove(&g->calls, g->calls.entries[i].key);
    Vector_for(&g->stack, i)
        g->stack.data[i].name = p->labels[loop->testLabel].names[i];
    g->repeated = loop;
    follows = BytecodeGenerator_emitWay(g, loop->test, ValueUse_None);
    while (!g->isStopped) {
        uint32_t label = BytecodeGenerator_nextLabel(g, loop->test, loop->testEnd);
        if (follows == loop->breakLabel) {
            behind = follows;
            if (label != ValueUse_None)
                BytecodeGenerator_emitJump(g, &g->labels[follows]);
        } else if (follows != ValueUse_None && (follows != label || g->labels[follows].isBound))
            BytecodeGenerator_emitJump(g, &g->labels[follows]);
        if (label == ValueUse_None)
            break;
        BytecodeGenerator_enterLabel(g, label);
        follows = BytecodeGenerator_emitWay(g, p->labels[label].position, label);
    }
    g->repeated = NULL;
    return follows == loop->breakLabel ? behind : ValueUse_None;
}

/// The blocks at the end that take an exception: `catch`, the completion type if there is a `finally`, a jump to the handler; for a list, what closes it, and the exception goes on.
static void BytecodeGenerator_emitExceptionHandlers(BytecodeGenerator *g)
{
    Vector_for(&g->exceptionHandlersToEmit, i) {
        GeneratorHandler *h = &g->handlers.data[g->exceptionHandlersToEmit.data[i]];
        h->target = g->codeBlock.writer.position;
        g->last.isValid = false;
        emit(g, op_catch, h->exceptionRegister, h->thrownValueRegister);
        if (h->completionTypeRegister)
            emit(g, op_mov, R(h->completionTypeRegister), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, h->type == Handler_Finally ? CompletionType_Throw : CompletionType_Normal)));
        BytecodeGenerator_emitJump(g, h->catchLabel ? h->catchLabel : &g->labels[h->label]);
    }
    BytecodeGenerator_keepAllRegisters(g);
    for (uint32_t i = 1; i < g->handlers.size; i++) {
        GeneratorHandler *h = &g->handlers.data[i];
        if (h->label != ValueUse_None || h->catchLabel)
            continue;
        RegisterID *exception = BytecodeGenerator_newTemporary(g);
        RegisterID_deref(exception);
        h->target = g->codeBlock.writer.position;
        g->last.isValid = false;
        if (h->settle) {
            BytecodeGenerator_emitSettleHandler(g, h, exception);
            continue;
        }
        if (h->iterable || h->rethrow) {
            g->handlerException = exception;
            RegisterID_ref(exception);
            BytecodeGenerator_emitIterationHandler(g, i);
            RegisterID_deref(exception);
            continue;
        }
        RegisterID *value = BytecodeGenerator_newRegister(g);
        emit(g, op_catch, R(exception), R(value));
        uint32_t behindCatch = g->codeBlock.writer.position;
        g->closing = i;
        g->emitStandIn(g, -1, NULL, 0);
        emit(g, op_throw, R(value));
        BytecodeGenerator_cover(g, behindCatch, h->outer);
    }
}

static void BytecodeGenerator_emitSpecialVariable(BytecodeGenerator *g, int variable, int op, uint8_t kind)
{
    if (variable < 0 || g->isStopped)
        return;
    uint8_t *operands = Arena_allocate(g->arena, 1);
    *operands = kind;
    uint32_t none;
    if (BytecodeGenerator_emitForm(g, op, operands, g->fd->byte_code.size + kind, &none) == Form_IsNotKnown && (!g->emitStandIn || !g->emitStandIn(g, op, operands, g->fd->byte_code.size + kind))) {
        g->isStopped = true;
        g->unwritten = op;
        return;
    }
    StackEntry e = BytecodeGenerator_pop(g);
    if (g->variables[variable])
        BytecodeGenerator_assign(g, g->variables[variable], &e);
    else
        BytecodeGenerator_putToScope(g, &e, ResolvedVariable_Local, variable, g->fd->vars[variable].var_name, false);
    RegisterID_deref(e.reg);
}

/// What the parser leaves to resolve_labels(): the variables that a function has without a declaration. `this` is the register of the frame.
static void BytecodeGenerator_emitPrologue(BytecodeGenerator *g)
{
    JSFunctionDef *fd = g->fd;
    int arguments = fd->has_parameter_expressions ? fd->arguments_arg_idx : fd->arguments_var_idx;
    bool isBody = g->part == GeneratorPart_Body;

    BytecodeGenerator_emitSpecialVariable(g, fd->home_object_var_idx, OP_special_object, OP_SPECIAL_OBJECT_HOME_OBJECT);
    BytecodeGenerator_emitSpecialVariable(g, fd->this_active_func_var_idx, OP_special_object, OP_SPECIAL_OBJECT_THIS_FUNC);
    BytecodeGenerator_emitSpecialVariable(g, fd->new_target_var_idx, OP_special_object, OP_SPECIAL_OBJECT_NEW_TARGET);
    if (g->specializationKind == CodeForConstruct && g->constructorKind != ConstructorKind_Extends) {
        emit(g, op_create_this, R(&g->thisRegister), R(&g->thisRegister), 0);
        g->last.isValid = false;
    }
    if (g->specializationKind == CodeForConstruct && g->constructorKind == ConstructorKind_Extends && fd->new_target_var_idx < 0) {
        g->newTargetRegister = RegisterID_ref(BytecodeGenerator_newRegister(g));
        BytecodeGenerator_emitMove(g, g->newTargetRegister, &g->thisRegister);
    }
    if (g->part == GeneratorPart_Wrapper && fd->func_type != JS_PARSE_FUNC_ARROW && fd->this_var_idx < 0 && !fd->is_strict_mode)
        emit(g, op_to_this, R(&g->thisRegister), 0);
    if (fd->this_var_idx >= 0) {
        RegisterID *variable = g->variables[fd->this_var_idx];
        RegisterID *value = fd->is_derived_class_constructor ? BytecodeGenerator_addConstant(g, GeneratorConstant_Empty, 0) : &g->thisRegister;
        if (g->constructorKind == ConstructorKind_None && g->specializationKind == CodeForCall && !isBody)
            emit(g, op_to_this, R(value), fd->is_strict_mode);
        if (variable)
            BytecodeGenerator_emitMove(g, variable, value);
        else
            BytecodeGenerator_putToScope(g, &(StackEntry){ .reg = value }, ResolvedVariable_Local, fd->this_var_idx, JS_ATOM_this, false);
    }
    if (arguments >= 0 && !isBody && !g->argumentsLengthOnly) {
        if (g->variables[arguments])
            BytecodeGenerator_emitMove(g, g->variables[arguments], g->argumentsRegister);
        else
            BytecodeGenerator_putToScope(g, &(StackEntry){ .reg = g->argumentsRegister }, ResolvedVariable_Local, arguments, JS_ATOM_arguments, false);
    }
    if (!isBody)
        BytecodeGenerator_emitSpecialVariable(g, fd->func_var_idx, OP_special_object, OP_SPECIAL_OBJECT_THIS_FUNC);
}

static uint8_t JSFunctionDef_parseMode(const JSFunctionDef *fd, bool isBody)
{
    bool isArrow = fd->func_type == JS_PARSE_FUNC_ARROW, isMethod = fd->func_type == JS_PARSE_FUNC_METHOD;
    if (fd->module)
        return SourceParseMode_ModuleEvaluateMode;
    switch (fd->func_kind) {
    case JS_FUNC_GENERATOR: return isBody ? SourceParseMode_GeneratorBodyMode : isMethod ? SourceParseMode_GeneratorWrapperMethodMode : SourceParseMode_GeneratorWrapperFunctionMode;
    case JS_FUNC_ASYNC:
        if (!isBody)
            return isArrow ? SourceParseMode_AsyncArrowFunctionMode : isMethod ? SourceParseMode_AsyncMethodMode : SourceParseMode_AsyncFunctionMode;
        return isArrow ? SourceParseMode_AsyncArrowFunctionBodyMode : SourceParseMode_AsyncFunctionBodyMode;
    case JS_FUNC_ASYNC_GENERATOR: return isBody ? SourceParseMode_AsyncGeneratorBodyMode : isMethod ? SourceParseMode_AsyncGeneratorWrapperMethodMode : SourceParseMode_AsyncGeneratorWrapperFunctionMode;
    default: break;
    }
    if (fd->is_eval || fd->is_global_var)
        return fd->module ? SourceParseMode_ModuleAnalyzeMode : SourceParseMode_ProgramMode;
    if (fd->is_class_fields_init || fd->func_type == JS_PARSE_FUNC_CLASS_STATIC_INIT)
        return fd->is_class_fields_init ? SourceParseMode_ClassFieldInitializerMode : SourceParseMode_ClassStaticBlockMode;
    return isArrow ? SourceParseMode_ArrowFunctionMode : isMethod ? SourceParseMode_MethodMode : fd->func_type == JS_PARSE_FUNC_GETTER ? SourceParseMode_GetterMode :
        fd->func_type == JS_PARSE_FUNC_SETTER ? SourceParseMode_SetterMode : SourceParseMode_NormalFunctionMode;
}

static bool GeneratorHandler_isInside(const BytecodeGenerator *g, uint32_t handler, uint32_t outer)
{
    while (handler && handler != outer)
        handler = g->handlers.data[handler].outer;
    return handler != 0;
}

static uint32_t GeneratorHandler_depth(const BytecodeGenerator *g, uint32_t handler)
{
    uint32_t depth = 0;
    for (; handler; handler = g->handlers.data[handler].outer)
        depth++;
    return depth;
}

/// The ranges as JavaScriptCore has them: one of a handler goes over those that lie inside of it, which stand in front of it in the list.
static void BytecodeGenerator_addExceptionHandlers(BytecodeGenerator *g)
{
    for (uint32_t i = 0; i < g->ranges.size; i++) {
        GeneratorRange range = g->ranges.data[i];
        bool isAdded = false;
        for (uint32_t k = i; k-- && g->ranges.data[k].end == g->ranges.data[k + 1].start && GeneratorHandler_isInside(g, g->ranges.data[k].handler, range.handler);)
            isAdded |= g->ranges.data[k].handler == range.handler;
        if (isAdded)
            continue;
        for (uint32_t k = i + 1; k < g->ranges.size && g->ranges.data[k].start == g->ranges.data[k - 1].end && GeneratorHandler_isInside(g, g->ranges.data[k].handler, range.handler); k++)
            if (g->ranges.data[k].handler == range.handler)
                range.end = g->ranges.data[k].end;
        const GeneratorHandler *h = &g->handlers.data[range.handler];
        UnlinkedHandlerInfo handler = { range.start, range.end, h->target, h->settle ? Handler_SynthesizedCatch : h->label == ValueUse_None && !h->catchLabel ? Handler_SynthesizedFinally : h->type };
        uint32_t at = g->codeBlock.exceptionHandlers.size, depth = GeneratorHandler_depth(g, range.handler);
        Vector_append(g->arena, &g->codeBlock.exceptionHandlers, handler);
        Vector_append(g->arena, &g->handlerDepths, depth);
        for (; at && (g->codeBlock.exceptionHandlers.data[at - 1].end > range.end || (g->codeBlock.exceptionHandlers.data[at - 1].end == range.end && g->handlerDepths.data[at - 1] < depth)); at--) {
            g->codeBlock.exceptionHandlers.data[at] = g->codeBlock.exceptionHandlers.data[at - 1];
            g->handlerDepths.data[at] = g->handlerDepths.data[at - 1];
        }
        g->codeBlock.exceptionHandlers.data[at] = handler;
        g->handlerDepths.data[at] = depth;
    }
}

/// The place of a `...rest` with a name among the parameters, or -1. The parser counts it as the last one.
static int restParameterOf(const JSFunctionDef *fd)
{
    const uint8_t *code = fd->byte_code.buf;
    if (fd->has_simple_parameter_list || !fd->arg_count)
        return -1;
    for (uint32_t position = 0; position < fd->byte_code.size; position += opcode_info[code[position]].size)
        if (code[position] == OP_rest)
            return get_u16(code + position + 1) == fd->arg_count - 1 ? fd->arg_count - 1 : -1;
    return -1;
}
/// What stands in the UnlinkedCodeBlock beside its text. All of it lies on the arena of the generator, but for the metadata table; the owner copies it. Constants, SymbolTables and functions are
/// values of the engine: `constants` and `functions` say which, whoever makes the cell enters them.
static void BytecodeGenerator_finish(BytecodeGenerator *g)
{
    const JSFunctionDef *fd = g->fd;
    UnlinkedCodeBlock *u = g->unlinkedCodeBlock;

    BytecodeGenerator_addExceptionHandlers(g);
    u->parseMode = JSFunctionDef_parseMode(fd, g->part == GeneratorPart_Body);
    u->isStrict = fd->is_strict_mode;
    u->constructorKind = g->constructorKind;
    u->usesCallEval = fd->has_eval_call;
    u->numParameters = fd->module ? 6 : g->part == GeneratorPart_Body ? JSGeneratorArgument_ResumeMode + 1 : fd->arg_count + (g->part == GeneratorPart_Wrapper || restParameterOf(fd) < 0);
    if (fd->module)
        u->moduleEnvironmentSymbolTableConstant = R(BytecodeGenerator_addConstant(g, GeneratorConstant_SymbolTable, g->varScope));
    u->numVars = g->firstTemporary;
    u->numCalleeLocals = (g->numCalleeLocals + stackAlignmentRegisters - 1) / stackAlignmentRegisters * stackAlignmentRegisters;
    u->thisRegister = CallFrame_thisArgumentOffset;
    u->scopeRegister = R(&g->scopeRegister);
    u->constantRegisterCount = g->constants.size;
    u->identifiers = g->identifiers.data;
    u->identifierCount = g->identifiers.size;
    u->functionExprCount = g->functions.size;
    u->functionDeclCount = g->functionDecls.size;
    u->codeType = BytecodeGenerator_codeType(fd);
    u->loopHints = g->loopHints.data;
    u->loopHintCount = g->loopHints.size;
    BytecodeGenerator_generatorify(g);
    UnlinkedCodeBlockGenerator_sync(&g->codeBlock);
    u->bytecodeCost = u->instructionsSize;
}

static int ValueStart_compare(const void *a, const void *b)
{
    const uint32_t *x = a, *y = b;
    return x[0] != y[0] ? (x[0] < y[0] ? -1 : 1) : x[1] > y[1] ? -1 : x[1] < y[1];
}

/// False: the stack code cannot be read, or it has an instruction that is not written yet (`unwritten`).
static bool BytecodeGenerator_generate(BytecodeGenerator *g)
{
    JSFunctionDef *fd = g->fd;
    const uint8_t *code = fd->byte_code.buf;
    uint32_t follows = ValueUse_None;

    g->constructorKind = fd->is_derived_class_constructor ? ConstructorKind_Extends : fd->func_type == JS_PARSE_FUNC_CLASS_CONSTRUCTOR ? ConstructorKind_Base : ConstructorKind_None;
    if (!BytecodeGenerator_placeModuleVariables(g)) {
        g->isOutOfMemory = true;
        return false;
    }
    if (!StackPictures_compute(&g->pictures, g->arena, fd))
        return false;
    StackPictures_collect(&g->pictures);
    g->unlinkedCodeBlock = Arena_allocate(g->arena, sizeof *g->unlinkedCodeBlock);
    if (!(g->unlinkedCodeBlock->metadata = UnlinkedMetadataTable_create()))
        crashBecauseMemoryIsExhausted("the metadata table of a function");
    g->codeBlock = (UnlinkedCodeBlockGenerator){ .arena = g->arena, .codeBlock = g->unlinkedCodeBlock };
    JSInstructionStreamWriter_begin(&g->codeBlock.writer, g->arena);
    ExpressionInfoEncoder_begin(&g->codeBlock.expressionInfoEncoder, g->arena);
    g->labels = Arena_allocate(g->arena, (g->pictures.labelCount + 1) * sizeof *g->labels);
    Vector_append(g->arena, &g->handlers, (GeneratorHandler){ 0 });
    while (g->calleeLocals.size < 5)
        RegisterID_ref(BytecodeGenerator_newRegister(g));
    g->scopeRegister = *SegmentedVector_at(&g->calleeLocals, 4);
    g->variables = Arena_allocate(g->arena, (fd->var_count + 1) * sizeof *g->variables);
    g->parameters = Arena_allocate(g->arena, (fd->arg_count + 1) * sizeof *g->parameters);
    for (int i = 0; i < fd->arg_count; i++)
        g->parameters[i] = (RegisterID){ CallFrame_thisArgumentOffset + 1 + i, 1, false };
    if (g->part == GeneratorPart_Whole && restParameterOf(fd) >= 0)
        g->parameters[restParameterOf(fd)] = *RegisterID_ref(BytecodeGenerator_newRegister(g));
    g->thisRegister = (RegisterID){ CallFrame_thisArgumentOffset, 1, false };
    g->calleeRegister = (RegisterID){ CallFrameSlot_callee, 1, false };
    if (fd->this_var_idx >= 0 && !fd->vars[fd->this_var_idx].is_captured)
        g->variables[fd->this_var_idx] = &g->thisRegister;
    for (uint32_t i = 0; i < g->pictures.infoOfName.size; i++) {
        uint32_t name = g->pictures.infoOfName.entries[i].key;
        const ValueInfo *info = StackPictures_info(&g->pictures, name);
        if (info->start != ValueUse_None)
            Vector_append(g->arena, &g->valueStarts, (struct ValueStart){ info->start, name & StackName_Join ? g->pictures.labels[(name & ~StackName_Join) >> 8].position : name >> 3, name });
        if (info->assignment != ValueUse_None)
            Vector_append(g->arena, &g->valueStarts, (struct ValueStart){ info->assignment, name & StackName_Join ? g->pictures.labels[(name & ~StackName_Join) >> 8].position : name >> 3, name, true });
    }
    BytecodeGenerator_addRowStarts(g);
    if (g->valueStarts.size)
        qsort(g->valueStarts.data, g->valueStarts.size, sizeof *g->valueStarts.data, ValueStart_compare);
    for (uint32_t i = g->valueStarts.size; i--;)
        *HashMap_add(g->arena, &g->firstValueStart, g->valueStarts.data[i].start, 0, NULL) = i;
    memset(g->pictures.initialized, 0, g->pictures.variableWords * sizeof *g->pictures.initialized);
    emit(g, op_enter, 0);
    g->last.isValid = false;
    if (g->part == GeneratorPart_Body)
        BytecodeGenerator_beginBody(g);
    BytecodeGenerator_initializeScopes(g);
    g->isInPrologue = true;
    if (g->constructorKind != ConstructorKind_None && g->specializationKind == CodeForCall) {
        BytecodeGenerator_emitThrowNamed(g, "Cannot call a class constructor%s%s without |new|", "Cannot call a class constructor without |new|");
        BytecodeGenerator_finish(g);
        return !g->isStopped;
    }
    if (g->isStopped)
        return false;
    BytecodeGenerator_emitPrologue(g);
    if (g->isStopped)
        return false;
    g->isInPrologue = false;
    BytecodeGenerator_beginAsync(g);
    if (g->part == GeneratorPart_Body && fd->func_kind != JS_FUNC_ASYNC)
        BytecodeGenerator_emitFirstResume(g);
    follows = BytecodeGenerator_emitWay(g, g->part == GeneratorPart_Body && !fd->module ? g->parts->split : 0, ValueUse_None);
    while (!g->isStopped) {
        uint32_t label = BytecodeGenerator_nextLabel(g, 0, UINT32_MAX);
        if (follows != ValueUse_None && g->labels[follows].isBound) {
            BytecodeGenerator_emitJump(g, &g->labels[follows]);
            follows = ValueUse_None;
        }
        if (label == ValueUse_None)
            break;
        if (follows != ValueUse_None && follows != label && !g->pictures.labels[follows].isBehindPattern) {
            BytecodeGenerator_emitJump(g, &g->labels[follows]);
        } else if (follows != ValueUse_None)
            label = follows;
        BytecodeGenerator_enterLabel(g, label);
        uint64_t *loop = HashMap_find(&g->pictures.loopOfLabel, label);
        if (loop && g->pictures.loops.data[*loop].again == label)
            follows = BytecodeGenerator_emitTestAgain(g, &g->pictures.loops.data[*loop]);
        else
            follows = BytecodeGenerator_emitWay(g, g->pictures.labels[label].position, label);
    }
    if (g->isStopped)
        return false;
    if (g->deadEnd == g->codeBlock.writer.position && !g->settleLabel)
        emit(g, op_ret, R(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)));
    BytecodeGenerator_endAsync(g);
    BytecodeGenerator_emitExceptionHandlers(g);
    Vector_for(&g->jumps, i) {
        struct GeneratorJump *j = &g->jumps.data[i];
        if (!j->label->isBound)
            abort();
        if (!JSInstructionStreamWriter_setOperand(&g->codeBlock.writer, j->offset, j->operand, (int32_t)(j->label->location - j->offset)))
            UnlinkedCodeBlockGenerator_addOutOfLineJumpTarget(&g->codeBlock, j->offset, (int32_t)(j->label->location - j->offset));
    }
    Vector_for(&g->switchTables, i)
        BytecodeGenerator_endSwitch(g, &g->switchTables.data[i]);
    BytecodeGenerator_finish(g);
    return true;
}
