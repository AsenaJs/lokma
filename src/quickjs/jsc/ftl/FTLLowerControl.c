/// Control flow, frame, entries and the nodes that write no code. Follows ftl/FTLLowerDFGToB3.cpp of JavaScriptCore (BSD), the lowering of control flow. Phi, Upsilon, Jump, Return, stack accesses and constants are in
/// FTLLowerDFGToB3.c.
#include "ftl.h"
#include "dfg_codegen.h"
#include "heap.h"
#include "frame.h"
#include "operations.h"
#include "options.h"
#include "watch.h"
#include "assembler.h"
#include "FTLExceptionTarget.h"

#define SELF(name) FTLLowerDFGToB3_##name
#define USE(e) DFGEdge_useKind(e)

FTL_NODE(LoopHint) { (void)l, (void)node; }

static void checkChildren(FTLLowerDFGToB3 *l, DFGNode *node)
{
    DFG_DO_TO_CHILDREN(l->graph, node, e)
        SELF(speculateEdge)(l, *e);
}
FTL_NODE(Phantom) { checkChildren(l, node); }
FTL_NODE(Check) { checkChildren(l, node); }
FTL_NODE(CheckVarargs) { checkChildren(l, node); }

static LValue realmOf(FTLLowerDFGToB3 *l)
{
    return SELF(weakPointer)(l, (JSCell *)DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject);
}

FTL_NODE(ForceOSRExit) { (void)node; SELF(terminate)(l, ExitKind_InadequateCoverage); }
FTL_NODE(Unreachable) { (void)node; SELF(crash)(l); }
FTL_NODE(Throw)
{
    LValue error = SELF(lowJSValue)(l, FTL_CHILD1);
    FTL_VM_CALL(l, B3_Void, ThrowDFG, realmOf(l), error);
    FTLOutput_unreachable(&l->out);
}
FTL_NODE(ThrowStaticError)
{
    LValue message = SELF(lowString)(l, FTL_CHILD1);
    FTL_VM_CALL(l, B3_Void, ThrowStaticError, realmOf(l), message, FTLOutput_constInt32(&l->out, (int32_t)node->opInfo));
    FTLOutput_unreachable(&l->out);
}

/// Of the lowering of comparisons.
LValue FTLLowerDFGToB3_boolify(FTLLowerDFGToB3 *l, DFGEdge e);
FTL_NODE(Branch)
{
    const DFGBranchData *data = DFGNode_branchData(node);
    FTLOutput_branch(&l->out, FTLLowerDFGToB3_boolify(l, FTL_CHILD1), (FTLWeightedTarget){ SELF(lowBlock)(l, data->taken.block), { data->taken.count } }, (FTLWeightedTarget){ SELF(lowBlock)(l, data->notTaken.block), { data->notTaken.count } });
}
FTL_NODE(EntrySwitch)
{
    const DFGEntrySwitchData *data = DFGNode_entrySwitchData(node);
    LBasicBlock *to = Arena_allocate(l->graph->arena, (data->cases.size + 1) * sizeof *to);
    Vector_for(&data->cases, i)
        to[i] = SELF(lowBlock)(l, data->cases.data[i]);
    FTLOutput_entrySwitch(&l->out, to, data->cases.size);
}

static uint16_t letterOf(const StringImpl *s, uint32_t i) { return s->hashAndFlags & StringImpl_flagIs8Bit ? ((const uint8_t *)s->data)[i] : ((const uint16_t *)s->data)[i]; }
static LBasicBlock fallThroughOf(FTLLowerDFGToB3 *l, const DFGSwitchData *data) { return SELF(lowBlock)(l, data->fallThrough.block); }
/// `value` is Int32 for numbers and for one letter, Int64 for cells and for atoms.
static void buildSwitch(FTLLowerDFGToB3 *l, const DFGSwitchData *data, LValue value)
{
    FTLOutput *o = &l->out;
    FTLSwitchCase *cases = Arena_allocate(l->graph->arena, (data->cases.size + 1) * sizeof *cases);
    Vector_for(&data->cases, i) {
        const DFGSwitchCase *c = &data->cases.data[i];
        const DFGLazyJSValue *v = &c->value;
        LValue key;
        if (data->kind == DFG_SwitchImm)
            key = FTLOutput_constInt32(o, JSValue_asInt32(v->value->value));
        else if (data->kind == DFG_SwitchCell)
            key = SELF(frozenPointer)(l, v->value);
        else {
            FTL_ASSERT(v->kind == DFG_KnownStringImpl);
            key = data->kind == DFG_SwitchChar ? FTLOutput_constInt32(o, letterOf(v->letters, 0)) : FTLOutput_constIntPtr(o, v->letters);
        }
        cases[i] = (FTLSwitchCase){ key, SELF(lowBlock)(l, c->target.block), { c->target.count } };
    }
    FTLOutput_switchInstruction(o, value, cases, data->cases.size, fallThroughOf(l, data), (FTLWeight){ data->fallThrough.count });
}
static void switchOnInt32(FTLLowerDFGToB3 *l, DFGNode *node, const DFGSwitchData *data)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == Int32Use) {
        buildSwitch(l, data, SELF(lowInt32)(l, FTL_CHILD1));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LBasicBlock isInt = FTLOutput_newBlock(o), isNotInt = FTLOutput_newBlock(o), isDouble = FTLOutput_newBlock(o), switchOnInts = FTLOutput_newBlock(o);
    LValue boxed = SELF(lowJSValue)(l, FTL_CHILD1);
    FTLOutput_branch(o, SELF(isNotInt32)(l, boxed, SpecFullTop), FTLWeightedTarget_unsure(isNotInt), FTLWeightedTarget_unsure(isInt));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isInt, isNotInt);
    FTLValueFromBlock from[2] = { FTLOutput_anchor(o, SELF(unboxInt32)(l, boxed)) };
    FTLOutput_jump(o, switchOnInts);
    FTLOutput_appendTo(o, isNotInt, isDouble);
    FTLOutput_branch(o, SELF(isCellOrMisc)(l, boxed, SELF(provenType)(l, FTL_CHILD1)), FTLWeightedTarget_usually(fallThroughOf(l, data)), FTLWeightedTarget_rarely(isDouble));
    FTLOutput_appendTo(o, isDouble, switchOnInts);
    LValue number = SELF(unboxDouble)(l, boxed, NULL), whole = FTLOutput_doubleToInt32(o, number);
    from[1] = FTLOutput_anchor(o, whole);
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, FTLOutput_intToDouble(o, whole), number), FTLWeightedTarget_unsure(switchOnInts), FTLWeightedTarget_unsure(fallThroughOf(l, data)));
    FTLOutput_appendTo(o, switchOnInts, lastNext);
    buildSwitch(l, data, FTLOutput_phi(o, B3_Int32, 2, from));
}
static void switchOnCell(FTLLowerDFGToB3 *l, DFGNode *node, const DFGSwitchData *data)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == CellUse) {
        buildSwitch(l, data, SELF(lowCell)(l, FTL_CHILD1));
        return;
    }
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LValue value = SELF(lowJSValue)(l, FTL_CHILD1);
    LBasicBlock cellCase = FTLOutput_newBlock(o);
    FTLOutput_branch(o, SELF(isCell)(l, value, SELF(provenType)(l, FTL_CHILD1)), FTLWeightedTarget_unsure(cellCase), FTLWeightedTarget_unsure(fallThroughOf(l, data)));
    FTLOutput_appendToBlock(o, cellCase);
    buildSwitch(l, data, value);
}
static LValue isRopeString(FTLLowerDFGToB3 *l, LValue string, DFGEdge e)
{
    if (!(SELF(provenType)(l, e) & SpecString & ~SpecStringResolved))
        return l->out.booleanFalse;
    return FTLOutput_testNonZeroPtr(&l->out, FTLOutput_loadPtrAt(&l->out, string, l->heaps->JSString_value), FTLOutput_constIntPtr(&l->out, (const void *)isRopeInPointer));
}
/// A text of any kind if the child may hold others, else the fall through.
static LValue textOrFallThrough(FTLLowerDFGToB3 *l, DFGNode *node, const DFGSwitchData *data)
{
    FTLOutput *o = &l->out;
    if (USE(FTL_CHILD1) == StringUse)
        return SELF(lowString)(l, FTL_CHILD1);
    FTL_ASSERT(USE(FTL_CHILD1) == UntypedUse);
    LValue value = SELF(lowJSValue)(l, FTL_CHILD1);
    LBasicBlock isCellCase = FTLOutput_newBlock(o), isStringCase = FTLOutput_newBlock(o);
    FTLOutput_branch(o, SELF(isCell)(l, value, SELF(provenType)(l, FTL_CHILD1)), FTLWeightedTarget_unsure(isCellCase), FTLWeightedTarget_unsure(fallThroughOf(l, data)));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isCellCase, isStringCase);
    FTLOutput_branch(o, SELF(isString)(l, value, SELF(provenType)(l, FTL_CHILD1) & SpecCell), FTLWeightedTarget_unsure(isStringCase), FTLWeightedTarget_unsure(fallThroughOf(l, data)));
    FTLOutput_appendTo(o, isStringCase, lastNext);
    return value;
}
static void switchOnLetter(FTLLowerDFGToB3 *l, DFGNode *node, const DFGSwitchData *data)
{
    FTLOutput *o = &l->out;
    LValue string = textOrFallThrough(l, node, data);
    LBasicBlock lengthIs1 = FTLOutput_newBlock(o), needResolution = FTLOutput_newBlock(o), resolved = FTLOutput_newBlock(o), is8Bit = FTLOutput_newBlock(o), is16Bit = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLValueFromBlock texts[2] = { FTLOutput_anchor(o, FTLOutput_loadPtrAt(o, string, l->heaps->JSString_value)) };
    FTLOutput_branch(o, isRopeString(l, string, FTL_CHILD1), FTLWeightedTarget_rarely(needResolution), FTLWeightedTarget_usually(resolved));
    LBasicBlock lastNext = FTLOutput_appendTo(o, needResolution, resolved);
    texts[1] = FTLOutput_anchor(o, FTL_VM_CALL(l, B3_Int64, ResolveRope, realmOf(l), string));
    FTLOutput_jump(o, resolved);
    FTLOutput_appendTo(o, resolved, lengthIs1);
    LValue text = FTLOutput_phi(o, B3_Int64, 2, texts);
    FTLOutput_branch(o, FTLOutput_notEqual(o, FTLOutput_load32NonNegativeAt(o, text, &l->heaps->StringImpl_length), o->int32One), FTLWeightedTarget_unsure(fallThroughOf(l, data)), FTLWeightedTarget_unsure(lengthIs1));
    FTLOutput_appendTo(o, lengthIs1, is8Bit);
    LValue letters = FTLOutput_loadPtrAt(o, text, &l->heaps->StringImpl_data);
    FTLOutput_branch(o, FTLOutput_testNonZero32(o, FTLOutput_load32At(o, text, &l->heaps->StringImpl_state), FTLOutput_constInt32(o, StringImpl_flagIs8Bit)), FTLWeightedTarget_unsure(is8Bit), FTLWeightedTarget_unsure(is16Bit));
    FTLOutput_appendTo(o, is8Bit, is16Bit);
    FTLValueFromBlock from[2] = { FTLOutput_anchor(o, FTLOutput_load8ZeroExt32At(o, letters, B3IndexedAbstractHeap_at(&l->heaps->characters8, 0))) };
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, is16Bit, continuation);
    from[1] = FTLOutput_anchor(o, FTLOutput_load16ZeroExt32At(o, letters, B3IndexedAbstractHeap_at(&l->heaps->characters16, 0)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    buildSwitch(l, data, FTLOutput_phi(o, B3_Int32, 2, from));
}

typedef struct StringSwitchCase { const StringImpl *string; LBasicBlock target; } StringSwitchCase;
typedef struct CharacterCase { uint8_t character; uint32_t begin, end; } CharacterCase;
/// stringLessThan of texts with letters of 8 bits.
static bool stringLessThan(const StringImpl *x, const StringImpl *y)
{
    for (uint32_t i = 0; i < x->length && i < y->length; i++) {
        if (letterOf(x, i) != letterOf(y, i))
            return letterOf(x, i) < letterOf(y, i);
    }
    return x->length < y->length;
}
static uint32_t lesser(uint32_t a, uint32_t b) { return a < b ? a : b; }
typedef struct TextSwitch { const DFGSwitchData *data; LValue buffer, length; const StringSwitchCase *cases; } TextSwitch;
static void switchStringRecurse(FTLLowerDFGToB3 *l, const TextSwitch *s, uint32_t numChecked, uint32_t begin, uint32_t end, uint32_t alreadyCheckedLength, bool checkedExactLength)
{
    FTLOutput *o = &l->out;
    const StringSwitchCase *cases = s->cases;
    const FTLWeightedTarget fallThrough = FTLWeightedTarget_unsure(fallThroughOf(l, s->data));
    if (begin == end) {
        FTLOutput_jump(o, fallThrough.target);
        return;
    }
    uint32_t minLength = cases[begin].string->length, commonChars = minLength;
    bool allLengthsEqual = true;
    for (uint32_t i = begin + 1; i < end; i++) {
        const uint32_t limit = lesser(cases[begin].string->length, cases[i].string->length);
        uint32_t mine = numChecked;
        while (mine < limit && letterOf(cases[begin].string, mine) == letterOf(cases[i].string, mine))
            mine++;
        commonChars = lesser(commonChars, mine);
        allLengthsEqual &= minLength == cases[i].string->length;
        minLength = lesser(minLength, cases[i].string->length);
    }
    FTL_ASSERT(!checkedExactLength || (alreadyCheckedLength == minLength && allLengthsEqual));
    FTL_ASSERT(minLength >= commonChars);
    if (!allLengthsEqual && alreadyCheckedLength < minLength)
        FTLOutput_check(o, FTLOutput_below(o, s->length, FTLOutput_constInt32(o, (int32_t)minLength)), fallThrough);
    if (allLengthsEqual && (alreadyCheckedLength < minLength || !checkedExactLength))
        FTLOutput_check(o, FTLOutput_notEqual(o, s->length, FTLOutput_constInt32(o, (int32_t)minLength)), fallThrough);
    for (uint32_t i = numChecked; i < commonChars; i++)
        FTLOutput_check(o, FTLOutput_notEqual(o, FTLOutput_load8ZeroExt32At(o, s->buffer, B3IndexedAbstractHeap_at(&l->heaps->characters8, i)), FTLOutput_constInt32(o, letterOf(cases[begin].string, i))), fallThrough);
    if (minLength == commonChars) {
        FTL_ASSERT(cases[begin].string->length == commonChars);
        if (allLengthsEqual) {
            FTL_ASSERT(end == begin + 1);
            FTLOutput_jump(o, cases[begin].target);
            return;
        }
        FTLOutput_check(o, FTLOutput_equal(o, s->length, FTLOutput_constInt32(o, (int32_t)commonChars)), FTLWeightedTarget_unsure(cases[begin].target));
        switchStringRecurse(l, s, commonChars, begin + 1, end, minLength + 1, false);
        return;
    }
    FTL_ASSERT(end >= begin + 2);
    LValue uncheckedChar = FTLOutput_load8ZeroExt32At(o, s->buffer, B3IndexedAbstractHeap_at(&l->heaps->characters8, commonChars));
    CharacterCase *characters = Arena_allocate(l->graph->arena, (end - begin) * sizeof *characters);
    uint32_t count = 0;
    for (uint32_t i = begin; i < end; i++) {
        const uint8_t c = (uint8_t)letterOf(cases[i].string, commonChars);
        if (count && characters[count - 1].character == c)
            characters[count - 1].end = i + 1;
        else
            characters[count++] = (CharacterCase){ c, i, i + 1 };
    }
    LBasicBlock *blocks = Arena_allocate(l->graph->arena, (count + 1) * sizeof *blocks);
    FTLSwitchCase *switchCases = Arena_allocate(l->graph->arena, count * sizeof *switchCases);
    for (uint32_t i = 0; i < count; i++) {
        blocks[i] = FTLOutput_newBlock(o);
        switchCases[i] = (FTLSwitchCase){ FTLOutput_constInt32(o, characters[i].character), blocks[i], FTLWeight_unset };
    }
    FTLOutput_switchInstruction(o, uncheckedChar, switchCases, count, fallThrough.target, FTLWeight_unset);
    LBasicBlock lastNext = blocks[count] = o->nextBlock;
    for (uint32_t i = 0; i < count; i++) {
        FTLOutput_appendTo(o, blocks[i], blocks[i + 1]);
        switchStringRecurse(l, s, commonChars + 1, characters[i].begin, characters[i].end, minLength, allLengthsEqual);
    }
    FTL_ASSERT(o->nextBlock == lastNext);
}
static void switchStringSlow(FTLLowerDFGToB3 *l, const DFGSwitchData *data, LValue string)
{
    FTLOutput *o = &l->out;
    const UnlinkedStringJumpTable *table = l->graph->unlinkedStringSwitchJumpTables.data[data->switchTableIndex];
    LValue branchIndex = FTL_VM_CALL(l, B3_Int32, SwitchStringAndGetIndex, realmOf(l), FTLOutput_constIntPtr(o, table), string);
    FTLSwitchCase *cases = Arena_allocate(l->graph->arena, (data->cases.size + 1) * sizeof *cases);
    bool *alreadyHandled = Arena_allocate(l->graph->arena, table->size + 1);
    memset(alreadyHandled, 0, table->size + 1);
    uint32_t count = 0;
    Vector_for(&data->cases, i) {
        const DFGSwitchCase *c = &data->cases.data[i];
        uint32_t k = 0;
        while (k < table->size && table->offsetTable[k].key != c->value.letters)
            k++;
        FTL_ASSERT(k < table->size);
        const uint32_t index = table->offsetTable[k].indexInTable;
        FTL_ASSERT(index < table->size);
        if (alreadyHandled[index])
            continue;
        alreadyHandled[index] = true;
        cases[count++] = (FTLSwitchCase){ FTLOutput_constInt32(o, (int32_t)index), SELF(lowBlock)(l, c->target.block), { c->target.count } };
    }
    FTLOutput_switchInstruction(o, branchIndex, cases, count, fallThroughOf(l, data), (FTLWeight){ data->fallThrough.count });
}
static void switchString(FTLLowerDFGToB3 *l, const DFGSwitchData *data, LValue string, DFGEdge e)
{
    FTLOutput *o = &l->out;
    bool canDoBinarySwitch = true;
    uint32_t totalLength = 0;
    Vector_for(&data->cases, i) {
        const StringImpl *s = data->cases.data[i].value.letters;
        if (!(s->hashAndFlags & StringImpl_flagIs8Bit) || s->length > Options.maximumBinaryStringSwitchCaseLength) {
            canDoBinarySwitch = false;
            break;
        }
        totalLength += s->length;
    }
    if (!canDoBinarySwitch || totalLength > Options.maximumBinaryStringSwitchTotalLength) {
        switchStringSlow(l, data, string);
        return;
    }
    LBasicBlock hasImpl = FTLOutput_newBlock(o), is8Bit = FTLOutput_newBlock(o), isRope = FTLOutput_newBlock(o), isSubstring = FTLOutput_newBlock(o), substring = FTLOutput_newBlock(o), concatRope = FTLOutput_newBlock(o),
        resolveConcatRope = FTLOutput_newBlock(o), resolvedConcatRope = FTLOutput_newBlock(o), binarySwitch = FTLOutput_newBlock(o), slow = FTLOutput_newBlock(o);
    LValue flag8Bit = FTLOutput_constInt32(o, StringImpl_flagIs8Bit);
    FTLOutput_branch(o, isRopeString(l, string, e), FTLWeightedTarget_rarely(isRope), FTLWeightedTarget_usually(hasImpl));
    LBasicBlock lastNext = FTLOutput_appendTo(o, hasImpl, is8Bit);
    LValue text = FTLOutput_loadPtrAt(o, string, l->heaps->JSString_value), length = FTLOutput_load32At(o, text, &l->heaps->StringImpl_length);
    FTLOutput_branch(o, FTLOutput_testIsZero32(o, FTLOutput_load32At(o, text, &l->heaps->StringImpl_state), flag8Bit), FTLWeightedTarget_rarely(slow), FTLWeightedTarget_usually(is8Bit));
    FTLOutput_appendTo(o, is8Bit, isRope);
    FTLValueFromBlock buffers[3] = { FTLOutput_anchor(o, FTLOutput_loadPtrAt(o, text, &l->heaps->StringImpl_data)) }, lengths[3] = { FTLOutput_anchor(o, length) };
    FTLOutput_jump(o, binarySwitch);
    FTLOutput_appendTo(o, isRope, isSubstring);
    LValue fiber0 = FTLOutput_loadPtrAt(o, string, &l->heaps->JSRopeString_fiber0);
    FTLOutput_branch(o, FTLOutput_testIsZeroPtr(o, fiber0, FTLOutput_constIntPtr(o, (const void *)isSubstringInPointer)), FTLWeightedTarget_unsure(concatRope), FTLWeightedTarget_unsure(isSubstring));
    FTLOutput_appendTo(o, isSubstring, substring);
    LValue lower = FTLOutput_load64At(o, string, &l->heaps->JSRopeString_fiber1), upper = FTLOutput_load64At(o, string, &l->heaps->JSRopeString_fiber2), by32 = FTLOutput_constInt32(o, 32);
    LValue base = FTLOutput_bitOr(o, FTLOutput_lShr(o, lower, by32), FTLOutput_shl(o, FTLOutput_bitAnd(o, upper, FTLOutput_constInt64(o, 0xffff)), by32)), offset = FTLOutput_lShr(o, upper, FTLOutput_constInt32(o, 16));
    LValue baseText = FTLOutput_loadPtrAt(o, base, l->heaps->JSString_value);
    FTLOutput_branch(o, FTLOutput_testIsZero32(o, FTLOutput_load32At(o, baseText, &l->heaps->StringImpl_state), flag8Bit), FTLWeightedTarget_unsure(concatRope), FTLWeightedTarget_unsure(substring));
    FTLOutput_appendTo(o, substring, concatRope);
    buffers[1] = FTLOutput_anchor(o, FTLOutput_add(o, FTLOutput_loadPtrAt(o, baseText, &l->heaps->StringImpl_data), offset));
    lengths[1] = FTLOutput_anchor(o, FTLOutput_load32NonNegativeAt(o, string, &l->heaps->JSRopeString_length));
    FTLOutput_jump(o, binarySwitch);
    FTLOutput_appendTo(o, concatRope, resolveConcatRope);
    const UnlinkedStringJumpTable *table = l->graph->unlinkedStringSwitchJumpTables.data[data->switchTableIndex];
    LValue ropeLength = FTLOutput_load32NonNegativeAt(o, string, &l->heaps->JSRopeString_length);
    FTLOutput_branch(o, FTLOutput_belowOrEqual(o, FTLOutput_sub(o, ropeLength, FTLOutput_constInt32(o, (int32_t)table->minLength)), FTLOutput_constInt32(o, (int32_t)(table->maxLength - table->minLength))), FTLWeightedTarget_unsure(resolveConcatRope), FTLWeightedTarget_unsure(fallThroughOf(l, data)));
    FTLOutput_appendTo(o, resolveConcatRope, resolvedConcatRope);
    LValue letters = FTL_VM_CALL(l, B3_Int64, SwitchStringResolveRopeAndGetCharacters8, realmOf(l), string);
    FTLOutput_branch(o, FTLOutput_isNull(o, letters), FTLWeightedTarget_rarely(slow), FTLWeightedTarget_usually(resolvedConcatRope));
    FTLOutput_appendTo(o, resolvedConcatRope, binarySwitch);
    buffers[2] = FTLOutput_anchor(o, letters);
    lengths[2] = FTLOutput_anchor(o, ropeLength);
    FTLOutput_jump(o, binarySwitch);
    FTLOutput_appendTo(o, binarySwitch, slow);
    TextSwitch s = { data, FTLOutput_phi(o, B3_Int64, 3, buffers), FTLOutput_phi(o, B3_Int32, 3, lengths), NULL };
    StringSwitchCase *cases = Arena_allocate(l->graph->arena, (data->cases.size + 1) * sizeof *cases);
    Vector_for(&data->cases, i) {
        const StringSwitchCase c = { data->cases.data[i].value.letters, SELF(lowBlock)(l, data->cases.data[i].target.block) };
        uint32_t at = i;
        for (; at && stringLessThan(c.string, cases[at - 1].string); at--)
            cases[at] = cases[at - 1];
        cases[at] = c;
    }
    s.cases = cases;
    switchStringRecurse(l, &s, 0, 0, data->cases.size, 0, false);
    FTLOutput_appendTo(o, slow, lastNext);
    switchStringSlow(l, data, string);
}
FTL_NODE(Switch)
{
    const DFGSwitchData *data = DFGNode_switchData(node);
    switch ((DFGSwitchKind)data->kind) {
    case DFG_SwitchImm: switchOnInt32(l, node, data); return;
    case DFG_SwitchCell: switchOnCell(l, node, data); return;
    case DFG_SwitchString:
        if (USE(FTL_CHILD1) == StringIdentUse) {
            buildSwitch(l, data, SELF(lowStringIdent)(l, FTL_CHILD1));
            return;
        }
        switchString(l, data, textOrFallThrough(l, node, data), FTL_CHILD1);
        return;
    case DFG_SwitchChar: switchOnLetter(l, node, data); return;
    }
    FTL_CRASH("a kind of switch");
}

static VirtualRegister argumentCountOf(const InlineCallFrame *f) { return f ? f->argumentCountRegister : (VirtualRegister)CallFrameSlot_argumentCountIncludingThis; }
/// AssemblyHelpers::argumentsStart: the first argument behind `this`.
static VirtualRegister argumentsStart(const InlineCallFrame *f)
{
    if (!f)
        return CallFrameSlot_firstArgument;
    return f->argumentsWithFixupCount <= 1 ? virtualRegisterForLocal(0) : f->argumentsWithFixup[1].source.virtualReg;
}

FTL_NODE(ExtractOSREntryLocal) { SELF(setJSValue)(l, FTLOutput_load64(&l->out, FTLOutput_absolute(&l->out, &l->ftlState->jitCode->entryBuffer[DFGNode_unlinkedOperand(node).value]))); }
/// The locals of a function that is entered at a `catch`; the entry fills them, and nothing behind ClearCatchLocals reads them.
static ScratchBuffer *catchOSREntryBuffer(FTLLowerDFGToB3 *l)
{
    DFGCommonData *common = l->ftlState->jitCode->dfgCommon;
    if (!common->catchOSREntryBuffer)
        common->catchOSREntryBuffer = VM_scratchBufferForSize(l->graph->vm, sizeof(JSValue) * (l->graph->maxLocalsForCatchOSREntry ? l->graph->maxLocalsForCatchOSREntry : 1));
    return common->catchOSREntryBuffer;
}
FTL_NODE(ExtractCatchLocal) { SELF(setJSValue)(l, FTLOutput_load64(&l->out, FTLOutput_absolute(&l->out, &catchOSREntryBuffer(l)->values[(uint32_t)node->opInfo]))); }
FTL_NODE(ClearCatchLocals)
{
    (void)node;
    FTLOutput_storePtr(&l->out, l->out.intPtrZero, FTLOutput_absolute(&l->out, &catchOSREntryBuffer(l)->activeLength));
}
FTL_NODE(ExtractFromTuple)
{
    const uint32_t index = DFGNode_tupleOffset(DFGEdge_node(FTL_CHILD1)) + (uint32_t)node->opInfo;
    const FTLLoweredNodeValue v = l->tupleValues[index];
    FTL_ASSERT(SELF(isValid)(l, v));
    switch (l->graph->tupleData.data[index].resultFlags) {
    case NodeResultJS: case NodeResultNumber: SELF(setJSValue)(l, v.value); return;
    case NodeResultDouble: SELF(setDouble)(l, v.value); return;
    case NodeResultInt32: SELF(setInt32)(l, v.value); return;
    case NodeResultBoolean: SELF(setBoolean)(l, v.value); return;
    case NodeResultStorage: SELF(setStorage)(l, v.value); return;
    default: break;
    }
    FTL_CRASH("a kind of result in a tuple");
}

static const void *symbolOfHandleTraps(void) { extern char handleTraps[] __asm__("operationHandleTraps"); return handleTraps; }
static FTLLazySlowPathCode makeTrapCall(FTLState *s, const B3ValueRep *locations, uint32_t count, void *data)
{
    (void)s, (void)locations, (void)count;
    const EmitArg realm = { .kind = Arg_BigImm, .value = (int64_t)(intptr_t)data };
    return FTL_createLazyCallGenerator(symbolOfHandleTraps(), InvalidReg, 1, &realm);
}
FTL_NODE(CheckTraps)
{
    (void)node;
    FTLOutput *o = &l->out;
    LBasicBlock needTrapHandling = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LValue trapBits = FTLOutput_load32(o, FTLOutput_absolute(o, &VM_fields(l->graph->vm)->trapBits));
    FTLOutput_branch(o, FTLOutput_testIsZero32(o, trapBits, FTLOutput_constInt32(o, VMTraps_AsyncEvents)), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(needTrapHandling));
    LBasicBlock lastNext = FTLOutput_appendTo(o, needTrapHandling, continuation);
    SELF(lazySlowPath)(l, makeTrapCall, DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject, 0, NULL);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}

/// The place in the code that becomes a jump when the code is thrown away, and the exit behind it.
typedef struct InvalidationSite { FTLState *state; FTLOSRExitDescriptor *descriptor; DFGNodeOrigin origin; uint32_t nodeIndex; } InvalidationSite;
typedef struct InvalidationReplacement { FTLState *state; Label place; uint32_t exitIndex; } InvalidationReplacement;
static void noteJumpReplacement(MacroAssembler *jit, void *data)
{
    const InvalidationReplacement *it = data;
    FTLState *s = it->state;
    const __typeof__(*s->jumpReplacements.data) replacement = { it->place, s->osrExitEntrances.data[it->exitIndex] };
    (void)jit;
    Vector_append(s->arena, &s->jumpReplacements, replacement);
}
static void generateInvalidationPoint(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const InvalidationSite *site = data;
    InvalidationReplacement *it = Arena_allocate(site->state->arena, sizeof *it);
    *it = (InvalidationReplacement){ site->state, MacroAssembler_watchpointLabel(jit), 0 };
    it->exitIndex = FTLOSRExitDescriptor_emitOSRExitLater(site->descriptor, site->state, ExitKind_UncountableInvalidation, site->origin, params, site->nodeIndex, 0);
    B3StackmapGenerationParams_addLatePath(params, noteJumpReplacement, it);
}
FTL_NODE(InvalidationPoint)
{
    (void)node;
    FTL_ASSERT(l->origin.exitOK);
    B3PatchpointValue *p = FTLOutput_patchpoint(&l->out, B3_Void);
    InvalidationSite *site = Arena_allocate(l->ftlState->arena, sizeof *site);
    *site = (InvalidationSite){ l->ftlState, FTLJITCode_appendOSRExitDescriptor(l->ftlState, DataFormatNone, NULL), l->origin, l->nodeIndexInGraph };
    SELF(buildExitArguments)(l, site->descriptor, l->origin.forExit, FTL_NO_VALUE, &p->stackmap);
    B3StackmapValue_setGenerator(&p->stackmap, generateInvalidationPoint, site);
    p->effects.terminal = false;
    p->effects.writesLocalState = false;
    p->effects.readsLocalState = false;
    p->effects.exitsSideways = true;
    p->effects.controlDependent = false;
    p->effects.writes = B3_HEAP_BOTTOM;
    p->effects.reads = B3_HEAP_TOP;
}
FTL_NODE(NotifyWrite)
{
    FTLOutput *o = &l->out;
    InlineWatchpointSet *set = (InlineWatchpointSet *)(uintptr_t)node->opInfo;
    LBasicBlock slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, slowPath);
    const WatchpointSet *known = InlineWatchpointSet_inflatedSetConcurrently(set);
    LValue inflated;
    if (known)
        inflated = FTLOutput_constIntPtr(o, known);
    else {
        LBasicBlock isNotThinInvalidated = FTLOutput_newBlock(o), isInflated = FTLOutput_newBlock(o);
        LValue data = FTLOutput_loadPtrAt(o, FTLOutput_constIntPtr(o, set), &l->heaps->InlineWatchpointSet_data);
        FTLOutput_branch(o, FTLOutput_equal(o, data, FTLOutput_constInt64(o, (int64_t)InlineWatchpointSet_encodeState(IsInvalidated))), FTLWeightedTarget_unsure(continuation),
            FTLWeightedTarget_unsure(isNotThinInvalidated));
        FTLOutput_appendTo(o, isNotThinInvalidated, isInflated);
        FTLOutput_branch(o, FTLOutput_testNonZeroPtr(o, data, o->intPtrOne), FTLWeightedTarget_unsure(slowPath), FTLWeightedTarget_unsure(isInflated));
        FTLOutput_appendTo(o, isInflated, slowPath);
        inflated = data;
    }
    LValue state = FTLOutput_load8ZeroExt32At(o, inflated, &l->heaps->WatchpointSet_state);
    FTLOutput_branch(o, FTLOutput_equal(o, state, FTLOutput_constInt32(o, IsInvalidated)), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(slowPath));
    FTLOutput_appendTo(o, slowPath, continuation);
    FTL_VM_CALL(l, B3_Void, NotifyWrite, l->vmValue, FTLOutput_constIntPtr(o, set));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}

/// DefineDataProperty and DefineAccessorProperty: one of four operations, by what is known of the key.
static void defineProperty(FTLLowerDFGToB3 *l, const DFGNode *node, const JITOperationID operations[4], uint32_t count, LValue *args)
{
    const DFGEdge key = *DFGGraph_varArgChild(l->graph, node, 1);
    JITOperationID operation = operations[0];
    switch ((int)USE(key)) {
    case StringUse: args[2] = SELF(lowString)(l, key), operation = operations[1]; break;
    case StringIdentUse:
        args[2] = FTLOutput_load32(&l->out, FTLOutput_addressIn(&l->out, &l->heaps->StringImpl_state, SELF(lowStringIdent)(l, key), offsetof(StringImpl, atom)));
        operation = operations[2];
        break;
    case SymbolUse: args[2] = SELF(lowSymbol)(l, key), operation = operations[3]; break;
    case Int32Use: args[2] = SELF(boxInt32)(l, SELF(lowInt32)(l, key)); break;
    case NumberUse:
        args[2] = SELF(lowJSValueManual)(l, key);
        FTL_TYPE_CHECK(FTL_jsValueValue(args[2]), key, SpecBytecodeNumber, SELF(isNotNumber)(l, args[2], SELF(provenType)(l, key)));
        break;
    case UntypedUse: args[2] = SELF(lowJSValue)(l, key); break;
    default: FTL_CRASH("a use kind");
    }
    args[0] = SELF(weakPointer)(l, (JSCell *)DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject);
    SELF(vmCall)(l, B3_Void, operation, count, args);
}
FTL_NODE(DefineDataProperty)
{
    static const JITOperationID operations[4] = { operationIDDefineDataProperty, operationIDDefineDataPropertyString, operationIDDefineDataPropertyStringIdent, operationIDDefineDataPropertySymbol };
    LValue args[5] = { NULL, SELF(lowObject)(l, *DFGGraph_varArgChild(l->graph, node, 0)) };
    args[3] = SELF(lowJSValue)(l, *DFGGraph_varArgChild(l->graph, node, 2));
    args[4] = SELF(lowInt32)(l, *DFGGraph_varArgChild(l->graph, node, 3));
    defineProperty(l, node, operations, 5, args);
}
FTL_NODE(DefineAccessorProperty)
{
    static const JITOperationID operations[4] = { operationIDDefineAccessorProperty, operationIDDefineAccessorPropertyString, operationIDDefineAccessorPropertyStringIdent, operationIDDefineAccessorPropertySymbol };
    LValue args[6] = { NULL, SELF(lowObject)(l, *DFGGraph_varArgChild(l->graph, node, 0)) };
    args[3] = SELF(lowCell)(l, *DFGGraph_varArgChild(l->graph, node, 2));
    args[4] = SELF(lowCell)(l, *DFGGraph_varArgChild(l->graph, node, 3));
    args[5] = SELF(lowInt32)(l, *DFGGraph_varArgChild(l->graph, node, 4));
    defineProperty(l, node, operations, 6, args);
}
