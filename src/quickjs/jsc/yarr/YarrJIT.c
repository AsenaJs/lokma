/// YarrGenerator: machine code for a regular expression. After yarr/YarrJIT.cpp, YarrJIT.h and YarrJITRegisters.h (two-clause BSD, Apple Inc. and the V8 project authors), in our own text.
///
/// The tree becomes a list of YarrOp. YarrGenerator_generate() walks it forwards and writes the matching code, YarrGenerator_backtrack() walks it backwards and writes the way back.
/// Departures: a stop (yarr.h, "A stop that somebody wants"), and the match limit gives JSRegExpJITCodeFailure like every other way to give up; no match begins in the middle of a pair (skipMiddleOfPair), and
/// `^.*x` with `m` does not match from the middle of a line (failInTheMiddleOfALine): both as in the interpreter, the standard and the stock bun.
#include "YarrGenerator.h"
#include "../assembler/LinkBuffer.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#if YARR_X64
static void storePair32_rrm(MacroAssembler *jit, GPRReg src1, GPRReg src2, Address a) { store32_rm(jit, src1, a), store32_rm(jit, src2, (Address){ a.base, a.offset + 4 }); }
static void loadPair32_mrr(MacroAssembler *jit, Address a, GPRReg dest1, GPRReg dest2) { load32_mr(jit, a, dest1), load32_mr(jit, (Address){ a.base, a.offset + 4 }, dest2); }
#endif

static bool isASCIIAlpha(uint32_t ch) { return (ch | 32) - 'a' < 26; }
static bool isBMP(uint32_t ch) { return ch <= 0xffff; }
static bool isSurrogate(uint32_t ch) { return (ch & 0xfffff800) == 0xd800; }
static bool ignoresCase(const PatternTerm *term) { return term->currentFlags & YarrFlag_IgnoreCase; }
static bool mayCall(const G *g) { return g->decodeSurrogatePairs || g->decode16BitForBackreferencesWithCalls; }
static bool shouldRecordSubpatterns(const G *g) { return g->executionMode == IncludeSubpatterns || g->needsInternalSubpatternOutput; }
static uint32_t roundUpToStackAlignment(uint32_t bytes) { return (bytes + 15) & ~15u; }
static void appendList(G *g, JumpList *to, const JumpList *from) { Vector_for(from, i) APPEND(to, from->data[i]); }
static void clearList(JumpList *list) { list->size = 0; }
static void linkList(G *g, JumpList *list) { JumpList_link(J, list); }

static void BacktrackingState_link(G *g)
{
    BacktrackingState *s = &g->backtrackingState;
    if (s->pendingReturns.size) {
        Label here = MacroAssembler_label(J);
        Vector_for(&s->pendingReturns, i) Vector_append(g->arena, &s->backtrackRecords, (ReturnAddressRecord){ s->pendingReturns.data[i], here });
        s->pendingReturns.size = 0;
    }
    linkList(g, &s->laterFailures);
    clearList(&s->laterFailures);
    s->pendingFallthrough = false;
}
static void BacktrackingState_linkTo(G *g, Label label)
{
    BacktrackingState *s = &g->backtrackingState;
    Vector_for(&s->pendingReturns, i) Vector_append(g->arena, &s->backtrackRecords, (ReturnAddressRecord){ s->pendingReturns.data[i], label });
    s->pendingReturns.size = 0;
    if (s->pendingFallthrough) LINK_TO(MacroAssembler_jump(J), label);
    JumpList_linkTo(J, &s->laterFailures, label);
    clearList(&s->laterFailures);
    s->pendingFallthrough = false;
}
static void BacktrackingState_takeBacktracksToJumpList(G *g, JumpList *list)
{
    BacktrackingState *s = &g->backtrackingState;
    if (s->pendingReturns.size) {
        Label here = MacroAssembler_label(J);
        Vector_for(&s->pendingReturns, i) Vector_append(g->arena, &s->backtrackRecords, (ReturnAddressRecord){ s->pendingReturns.data[i], here });
        s->pendingReturns.size = 0;
        s->pendingFallthrough = true;
    }
    if (s->pendingFallthrough) APPEND(list, MacroAssembler_jump(J));
    appendList(g, list, &s->laterFailures);
    clearList(&s->laterFailures);
    s->pendingFallthrough = false;
}
static void backtrackTo(G *g, Jump jump) { APPEND(&g->backtrackingState.laterFailures, jump); }
static void backtrackToList(G *g, const JumpList *list) { appendList(g, &g->backtrackingState.laterFailures, list); }
static void backtrackFallthrough(G *g) { g->backtrackingState.pendingFallthrough = true; }
typedef struct BacktrackTask { ReturnAddressRecord *records; uint32_t size; } BacktrackTask;
static void linkBacktrackRecords(LinkBuffer *l, void *data)
{
    const BacktrackTask *task = data;
    for (uint32_t i = 0; i < task->size; i++) LinkBuffer_patch(l, task->records[i].dataLabel, (uint64_t)(uintptr_t)LinkBuffer_locationOf(l, task->records[i].backtrackLocation));
}

static void advanceBy(G *g, GPRReg position, int32_t count)
{
    if (g->direction == Match_Backward) sub32_ir(J, TrustedImm(count), position);
    else add32_ir(J, TrustedImm(count), position);
}
static void advanceByRegister(G *g, GPRReg position, GPRReg count)
{
    if (g->direction == Match_Backward) sub32_rr(J, count, position);
    else add32_rr(J, count, position);
}
static void consumeIndex(G *g, uint32_t count) { advanceBy(g, R(index), (int32_t)count); }
static void rewindIndex(G *g, uint32_t count) { advanceBy(g, R(index), -(int32_t)count); }
static void rewindIndexByRegister(G *g, GPRReg count)
{
    if (g->direction == Match_Backward) add32_rr(J, count, R(index));
    else sub32_rr(J, count, R(index));
}
static void positionFromIndex(G *g, uint32_t negativeOffset, GPRReg dest)
{
    if (g->direction == Match_Backward) add32_irr(J, TrustedImm((int32_t)negativeOffset), R(index), dest);
    else sub32_rir(J, R(index), TrustedImm((int32_t)negativeOffset), dest);
}
static void addToIndex(G *g, int64_t count)
{
    if (count > 0) add32_ir(J, TrustedImm((int32_t)count), R(index));
    else if (count < 0) sub32_ir(J, TrustedImm((int32_t)-count), R(index));
}
static Jump jumpIfNoAvailableInput(G *g, uint32_t countToCheck)
{
    if (countToCheck) consumeIndex(g, countToCheck);
    if (g->direction == Match_Backward) return branch32_cri(J, LessThan, R(index), TrustedImm(0));
    return branch32_crr(J, Above, R(index), R(length));
}
static Jump checkInput(G *g)
{
    if (g->direction == Match_Backward) return branch32_cri(J, GreaterThanOrEqual, R(index), TrustedImm(0));
    return branch32_crr(J, BelowOrEqual, R(index), R(length));
}
static Jump checkNotEnoughInput(G *g, GPRReg additionalAmount)
{
    if (g->direction == Match_Backward) return branch32_crr(J, LessThan, R(index), additionalAmount);
    add32_rr(J, R(index), additionalAmount);
    return branch32_crr(J, Above, additionalAmount, R(length));
}
static Jump atEndOfInput(G *g)
{
    if (g->direction == Match_Backward) return branch32_cri(J, Equal, R(index), TrustedImm(0));
    return branch32_crr(J, Equal, R(index), R(length));
}
static Jump notAtEndOfInput(G *g)
{
    if (g->direction == Match_Backward) return branch32_cri(J, NotEqual, R(index), TrustedImm(0));
    return branch32_crr(J, NotEqual, R(index), R(length));
}

static BaseIndex negativeOffsetIndexedAddressFrom(G *g, uint32_t negativeCharacterOffset, GPRReg tempReg, GPRReg indexReg)
{
    GPRReg base = R(input);
    int64_t offset = g->direction == Match_Backward ? (int64_t)negativeCharacterOffset - 1 : -(int64_t)negativeCharacterOffset;
    int64_t largest = g->charSize == Char8 ? 0x7fffffff : 0x3fffffff;
    enum { offsetAdjustAmount = 0x40000000 };
    if (offset < -largest || offset > largest) {
        base = tempReg;
        move_rr(J, R(input), base);
        while (offset < -largest || offset > largest) {
            for (int i = 0; i < (g->charSize == Char8 ? 1 : 2); i++) add64_ir(J, TrustedImm(offset < 0 ? -offsetAdjustAmount : offsetAdjustAmount), base);
            offset += offset < 0 ? offsetAdjustAmount : -offsetAdjustAmount;
        }
    }
    return g->charSize == Char8 ? (BaseIndex){ base, indexReg, TimesOne, (int32_t)offset, Extend_None } : (BaseIndex){ base, indexReg, TimesTwo, (int32_t)offset * 2, Extend_None };
}
static BaseIndex negativeOffsetIndexedAddress(G *g, uint32_t negativeCharacterOffset, GPRReg tempReg) { return negativeOffsetIndexedAddressFrom(g, negativeCharacterOffset, tempReg, R(index)); }

static void tryReadUnicodeChar(G *g, BaseIndex address, GPRReg resultReg);
static void tryReadUnicodeCharBackward(G *g, BaseIndex address, GPRReg resultReg);
static void readCharacterRawFrom(G *g, uint32_t negativeCharacterOffset, GPRReg resultReg, GPRReg indexReg)
{
    BaseIndex address = negativeOffsetIndexedAddressFrom(g, negativeCharacterOffset, resultReg, indexReg);
    if (g->charSize == Char8) load8_xr(J, address, resultReg);
    else load16_xr(J, address, resultReg);
}
static void readCharacterFrom(G *g, uint32_t negativeCharacterOffset, GPRReg resultReg, GPRReg indexReg)
{
    if (!g->decodeSurrogatePairs) {
        readCharacterRawFrom(g, negativeCharacterOffset, resultReg, indexReg);
        return;
    }
    BaseIndex address = negativeOffsetIndexedAddressFrom(g, negativeCharacterOffset, resultReg, indexReg);
    if (g->direction == Match_Backward) tryReadUnicodeCharBackward(g, address, resultReg);
    else tryReadUnicodeChar(g, address, resultReg);
}
static void readCharacter(G *g, uint32_t negativeCharacterOffset, GPRReg resultReg) { readCharacterFrom(g, negativeCharacterOffset, resultReg, R(index)); }
static Jump jumpIfCharCond(G *g, RelationalCondition cond, uint32_t ch, uint32_t negativeCharacterOffset, GPRReg character, bool ignoreCase)
{
    readCharacter(g, negativeCharacterOffset, character);
    if (ignoreCase && isASCIIAlpha(ch)) {
        or32_ir(J, TrustedImm(0x20), character);
        ch |= 0x20;
    }
    return branch32_cri(J, cond, character, ScriptImm((int32_t)ch));
}

static Address offsetBy(Address a, int32_t bytes) { return (Address){ a.base, a.offset + bytes }; }
static Address frameAddress(const G *g)
{
    if (g->executionMode == InlineTest) return (Address){ stackPointerRegister, 0 };
    return (Address){ callFrameRegister, -(int32_t)(roundUpToStackAlignment(g->numberOfCalleeSaves * 8) + g->callFrameSizeInBytes) };
}
static Address frameSlot(const G *g, uint32_t frameLocation) { return offsetBy(frameAddress(g), (int32_t)frameLocation * 8); }
static void storeToFrame(G *g, GPRReg reg, uint32_t frameLocation) { store64_rm(J, reg, frameSlot(g, frameLocation)); }
static void storeNumberToFrame(G *g, int64_t value, uint32_t frameLocation) { store64_im(J, TrustedImm(value), frameSlot(g, frameLocation)); }
static DataLabelPtr storeToFrameWithPatch(G *g, uint32_t frameLocation) { return storePtrWithPatch_im(J, 0, frameSlot(g, frameLocation)); }
static void loadFromFrame(G *g, uint32_t frameLocation, GPRReg reg) { load64_mr(J, frameSlot(g, frameLocation), reg); }
static void loadFromFrameAndJump(G *g, uint32_t frameLocation) { farJump_m(J, frameSlot(g, frameLocation)); }
static Address subpatternBase(const G *g) { return g->needsInternalSubpatternOutput ? frameSlot(g, g->internalSubpatternOutputOffsetInFrame) : (Address){ R(output), 0 }; }
static Address subpatternStartAddress(const G *g, uint32_t subpatternId) { return offsetBy(subpatternBase(g), (int32_t)subpatternId * 8); }
static Address subpatternEndAddress(const G *g, uint32_t subpatternId) { return offsetBy(subpatternBase(g), (int32_t)subpatternId * 8 + 4); }
static Address duplicateNamedGroupAddress(const G *g, uint32_t id) { return offsetBy(subpatternBase(g), (int32_t)(((g->pattern->numSubpatterns + 1) * 2 + id - 1) * 4)); }
static void clearSubpattern(G *g, uint32_t subpattern) { store64_im(J, TrustedImm(-1), subpatternStartAddress(g, subpattern)); }
static void emitClearCapturesForTerm(G *g, const PatternTerm *term)
{
    if (!shouldRecordSubpatterns(g)) return;
    for (uint32_t i = term->parentheses.subpatternId; i <= term->parentheses.lastSubpatternId; i++) clearSubpattern(g, i);
}
static void emitClearAllCaptures(G *g)
{
    if (!shouldRecordSubpatterns(g)) return;
    for (uint32_t i = 0; i <= g->pattern->numSubpatterns; i++) clearSubpattern(g, i);
    for (uint32_t i = 1; i <= g->pattern->numDuplicateNamedCaptureGroups; i++) store32_im(J, TrustedImm(0), duplicateNamedGroupAddress(g, i));
}
static void setMatchStart(G *g, GPRReg reg)
{
    if (shouldRecordSubpatterns(g)) store32_rm(J, reg, subpatternStartAddress(g, 0));
    else move_rr(J, reg, R(output));
}
static void getMatchStart(G *g, GPRReg reg)
{
    if (shouldRecordSubpatterns(g)) load32_mr(J, subpatternStartAddress(g, 0), reg);
    else move_rr(J, R(output), reg);
}

static void storeDuplicateNamedGroupSubpatternId(G *g, uint32_t subpatternOfGroup, uint32_t subpattern)
{
    if (!g->pattern->numDuplicateNamedCaptureGroups) return;
    uint32_t group = g->pattern->duplicateNamedGroupForSubpatternId[subpatternOfGroup];
    if (group) store32_im(J, TrustedImm((int32_t)subpattern), duplicateNamedGroupAddress(g, group));
}
static bool recordsCapture(const G *g, const PatternTerm *term) { return term->capture && shouldRecordSubpatterns(g); }
static GPRReg positionOfCapture(G *g, uint32_t inputOffset, GPRReg temporary)
{
    if (!inputOffset) return R(index);
    positionFromIndex(g, inputOffset, temporary);
    return temporary;
}
static void emitCaptureStart(G *g, const PatternTerm *term, uint32_t checkedOffset, GPRReg temporary, uint32_t extraOffset)
{
    uint32_t id = term->parentheses.subpatternId;
    GPRReg position = positionOfCapture(g, checkedOffset - term->inputPosition + extraOffset, temporary);
    store32_rm(J, position, g->direction == Match_Backward ? subpatternEndAddress(g, id) : subpatternStartAddress(g, id));
}
static void emitCaptureEnd(G *g, const PatternTerm *term, uint32_t checkedOffset, GPRReg temporary)
{
    uint32_t id = term->parentheses.subpatternId;
    GPRReg position = positionOfCapture(g, checkedOffset - term->inputPosition, temporary);
    store32_rm(J, position, g->direction == Match_Backward ? subpatternStartAddress(g, id) : subpatternEndAddress(g, id));
    storeDuplicateNamedGroupSubpatternId(g, id, id);
}

/// Departure D1: where the match begins at the next letter, where a repeated group takes a context, and where a variable term is entered again on the way back.
static void emitStopCheck(G *g) { APPEND(&g->stopIsWanted, branchTest32_cai(J, NonZero, (AbsoluteAddress){ (const void *)&VM_fields(g->vm)->trapBits }, TrustedImm(YarrTrapMask))); }

static bool needsFrame(const G *g) { return mayCall(g) || g->callFrameSizeInBytes || g->containsNestedSubpatterns || g->numberOfCalleeSaves; }
static void calleeSaveRegisters(G *g)
{
#if YARR_X64
    if (g->containsNestedSubpatterns) g->calleeSaves[g->numberOfCalleeSaves++] = X86_ebx, g->calleeSaves[g->numberOfCalleeSaves++] = X86_r12;
    if (mayCall(g) || g->callFrameSizeInBytes) {
        for (GPRReg reg = X86_r13; reg <= X86_r15; reg++) g->calleeSaves[g->numberOfCalleeSaves++] = reg;
    } else if (g->pattern->numDuplicateNamedCaptureGroups) g->calleeSaves[g->numberOfCalleeSaves++] = X86_r14;
#else
    (void)g;
#endif
}
static void generateEnter(G *g)
{
    if (needsFrame(g)) emitFunctionPrologue(J);
    if (!g->numberOfCalleeSaves) return;
    sub64_rir(J, callFrameRegister, TrustedImm(roundUpToStackAlignment(g->numberOfCalleeSaves * 8)), stackPointerRegister);
    for (uint32_t i = 0; i < g->numberOfCalleeSaves; i++) store64_rm(J, g->calleeSaves[i], (Address){ callFrameRegister, -8 * (int32_t)(i + 1) });
}
static void generateReturn(G *g)
{
    if (g->executionMode == InlineTest) {
        APPEND(&g->inlinedMatched, MacroAssembler_jump(J));
        return;
    }
    for (uint32_t i = 0; i < g->numberOfCalleeSaves; i++) load64_mr(J, (Address){ callFrameRegister, -8 * (int32_t)(i + 1) }, g->calleeSaves[i]);
    if (needsFrame(g)) emitFunctionEpilogue(J);
    ret(J);
}
static void generateFailReturn(G *g)
{
    move_ir(J, TrustedImm(-1), R(returnRegister));
    move_ir(J, TrustedImm(0), R(returnRegister2));
    if (g->executionMode == InlineTest) {
        APPEND(&g->inlinedFailedMatch, MacroAssembler_jump(J));
        return;
    }
    generateReturn(g);
}
static void generateJITFailReturn(G *g)
{
    if (!g->abortExecution.size && !g->hitMatchLimit.size && !g->stopIsWanted.size) return;
    linkList(g, &g->abortExecution);
    linkList(g, &g->hitMatchLimit);
    linkList(g, &g->stopIsWanted);
    move_ir(J, TrustedImm((int64_t)JSRegExpJITCodeFailure), R(returnRegister));
    move_ir(J, TrustedImm(0), R(returnRegister2));
    generateReturn(g);
}

static void backtrackTermDefault(G *g, uint32_t opIndex) { backtrackToList(g, &g->ops.data[opIndex].jumps); }

/// One comparison of the fused letters. With a list for success the jump is taken on a match, otherwise the failure goes to `failed`.
static void appendComparison(G *g, JumpList *succeeded, JumpList *failed, uint32_t width, GPRReg character, uint64_t wanted)
{
    RelationalCondition cond = succeeded ? Equal : NotEqual;
    Imm imm = ScriptImm(width == 8 ? (int64_t)wanted : (int32_t)wanted);
    APPEND(succeeded ? succeeded : failed, width == 8 ? branch64_cri(J, cond, character, imm) : branch32_cri(J, cond, character, imm));
}
typedef Vector(YarrOp *) OpList;
static void insertEmpty(G *g, OpList *list, uint32_t count)
{
    uint32_t size = list->size;
    Vector_resize(g->arena, list, size + count);
    memmove(list->data + count, list->data, size * sizeof *list->data);
    memset(list->data, 0, count * sizeof *list->data);
}
static bool endsFusedLetters(const G *g, const YarrOp *op)
{
    const PatternTerm *term = op->term;
    if (op->op != Op_Term || term->quantityType != Quantifier_FixedCount || term->quantityMaxCount != 1) return true;
    if (term->type != Term_PatternCharacter && term->type != Term_CharacterClass) return true;
    if (!g->decodeSurrogatePairs) return false;
    if (term->type == Term_PatternCharacter) return !isBMP(term->patternCharacter) || isSurrogate(term->patternCharacter);
    return CharacterClass_hasNonBMPCharacters(term->characterClass) || term->invert;
}
static void generatePatternCharacterOnce(G *g, uint32_t opIndex, const MatchTargets *targets)
{
    YarrOp *op = &g->ops.data[opIndex];
    if (op->isDeadCode) return;
    JumpList *failed = targets->failed ? targets->failed : &op->jumps;
    const GPRReg character = R(regT0);
    uint32_t bytesOfLetter = g->charSize == Char8 ? 1 : 2, maxCharactersAtOnce = 8 / bytesOfLetter, bitsOfLetter = bytesOfLetter * 8;
    uint64_t charMask = g->charSize == Char8 ? 0xff : 0xffff;
    uint32_t firstChar = op->term->patternCharacter, firstPosition = op->term->inputPosition, lastPosition = firstPosition;
    bool have16BitCharacter = firstChar > 0xff;
    if (g->direction == Match_Backward || (g->decodeSurrogatePairs && (!isBMP(firstChar) || isSurrogate(firstChar)))) {
        uint32_t offset = op->checkedOffset - op->term->inputPosition;
        if (!targets->succeeded || g->ops.data[opIndex + 1].op == Op_Term) APPEND(failed, jumpIfCharCond(g, NotEqual, firstChar, offset, character, ignoresCase(op->term)));
        else APPEND(targets->succeeded, jumpIfCharCond(g, Equal, firstChar, offset, character, ignoresCase(op->term)));
        return;
    }
    OpList list = { 0 };
    Vector_append(g->arena, &list, op);
    for (uint32_t i = opIndex + 1; i < g->ops.size; i++) {
        YarrOp *currOp = &g->ops.data[i];
        if (endsFusedLetters(g, currOp)) break;
        uint32_t currPosition = currOp->term->inputPosition;
        enum { maxGroupingDistance = 16 };
        if (currPosition > lastPosition) {
            if (currPosition > lastPosition + maxGroupingDistance) break;
            Vector_resize(g->arena, &list, currPosition - firstPosition + 1);
            list.data[currPosition - firstPosition] = currOp;
            lastPosition = currPosition;
        } else if (currPosition < firstPosition) {
            if (currPosition + maxGroupingDistance < firstPosition) break;
            insertEmpty(g, &list, firstPosition - currPosition);
            list.data[0] = currOp;
            firstPosition = currPosition;
        } else list.data[currPosition - firstPosition] = currOp;
    }
    bool foundFirstCharTerm = list.data[0]->term->type == Term_PatternCharacter;
    uint32_t firstCharTermIndex = 0;
    for (uint32_t i = 1; i < list.size; i++) {
        YarrOp *currOp = list.data[i];
        if (!currOp) {
            if (foundFirstCharTerm) {
                list.size = i;
                break;
            }
            continue;
        }
        if (currOp->term->type != Term_PatternCharacter) continue;
        if (foundFirstCharTerm) currOp->isDeadCode = true;
        else foundFirstCharTerm = true, firstCharTermIndex = i;
        have16BitCharacter |= currOp->term->patternCharacter > 0xff;
    }
    list.data += firstCharTermIndex;
    list.size -= firstCharTermIndex;
    if (have16BitCharacter && g->charSize == Char8) {
        APPEND(failed, MacroAssembler_jump(J));
        return;
    }
    while (Vector_last(&list)->term->type == Term_CharacterClass) list.size--;
    uint32_t checkedOffset = list.data[0]->checkedOffset, startPosition = list.data[0]->term->inputPosition, count = 0, countBefore = 0;
    for (uint32_t at = 0; at < list.size; at += count, startPosition += count, countBefore = count) {
        while (at < list.size && list.data[at]->term->type != Term_PatternCharacter) at++, startPosition++;
        if (at == list.size) return;
        uint32_t remaining = list.size - at, back = 0;
        count = remaining < maxCharactersAtOnce ? remaining : maxCharactersAtOnce;
        switch (count) {
        case 3: count = countBefore >= 4 ? back = 1, 4 : 2; break;
        case 5: count = countBefore == 8 ? back = 3, 8 : 4; break;
        case 6: count = countBefore == 8 ? back = 2, 8 : 4; break;
        case 7: count = countBefore == 8 ? back = 1, 8 : 4, back = countBefore == 4 ? 1 : back; break;
        }
        at -= back;
        startPosition -= back;
        uint64_t allCharacters = 0, caseMask = 0, ignoredCharsMask = 0;
        uint32_t firstCharInLoad = at + back, lastCharInLoad = 0;
        for (uint32_t i = 0; i < count; i++) {
            uint32_t shift = bitsOfLetter * i;
            const PatternTerm *term = i < back ? NULL : list.data[at + i]->term;
            if (!term || term->type != Term_PatternCharacter) {
                ignoredCharsMask |= charMask << shift;
                continue;
            }
            lastCharInLoad = at + i;
            allCharacters |= (uint64_t)term->patternCharacter << shift;
            if (ignoresCase(term) && isASCIIAlpha(term->patternCharacter)) caseMask |= UINT64_C(32) << shift;
        }
        uint32_t real = lastCharInLoad - firstCharInLoad + 1, width = 1;
        while (width < real) width *= 2;
        bool isFinal = at + count >= list.size && g->ops.data[opIndex + list.size].op != Op_Term;
        JumpList *succeeded = isFinal ? targets->succeeded : NULL;
        uint32_t offset = checkedOffset - startPosition, bytes = width * bytesOfLetter;
        uint64_t used = bytes == 8 ? UINT64_MAX : (UINT64_C(1) << (bytes * 8)) - 1;
        BaseIndex address = negativeOffsetIndexedAddress(g, offset, character);
        switch (bytes) {
        case 1: load8_xr(J, address, character); break;
        case 2: load16_xr(J, address, character); break;
        case 4: load32_xr(J, address, character); break;
        case 8: load64_xr(J, address, character); break;
        }
        if (ignoredCharsMask & used) {
            if (bytes == 8) and64_ir(J, TrustedImm((int64_t)~ignoredCharsMask), character);
            else and32_ir(J, TrustedImm((int32_t)~ignoredCharsMask), character);
        }
        if (caseMask & used) {
            if (bytes == 8) or64_ir(J, TrustedImm((int64_t)caseMask), character);
            else or32_ir(J, TrustedImm((int32_t)caseMask), character);
        }
        appendComparison(g, succeeded, failed, bytes, character, (allCharacters | caseMask) & used);
    }
}
static void generatePatternCharacterFixed(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    uint32_t ch = term->patternCharacter, scaledMaxCount = term->quantityMaxCount * (isBMP(ch) ? 1 : 2);
    const GPRReg character = R(regT0), countRegister = R(regT1);
    if (g->decodeSurrogatePairs) APPEND(&op->jumps, jumpIfNoAvailableInput(g, 0));
    positionFromIndex(g, scaledMaxCount, countRegister);
    Label loop = MacroAssembler_label(J);
    readCharacterFrom(g, op->checkedOffset - term->inputPosition - scaledMaxCount, character, countRegister);
    if (ignoresCase(term) && isASCIIAlpha(ch)) {
        or32_ir(J, TrustedImm(0x20), character);
        ch |= 0x20;
    }
    APPEND(&op->jumps, branch32_cri(J, NotEqual, character, ScriptImm((int32_t)ch)));
    advanceBy(g, countRegister, g->decodeSurrogatePairs && !isBMP(ch) ? 2 : 1);
    LINK_TO(branch32_crr(J, NotEqual, countRegister, R(index)), loop);
}
static uint32_t widthOfLetter(const G *g, const PatternTerm *term) { return g->decodeSurrogatePairs && !isBMP(term->patternCharacter) ? 2 : 1; }
static bool cannotMatch(const G *g, uint32_t ch) { return ch > 0xff && g->charSize == Char8; }
/// One more turn of a letter that repeats: `failures` when there is none, with the index where it was.
static void matchOneMoreLetter(G *g, const YarrOp *op, JumpList *failures)
{
    const PatternTerm *term = op->term;
    APPEND(failures, jumpIfCharCond(g, NotEqual, term->patternCharacter, op->checkedOffset - term->inputPosition, R(regT0), ignoresCase(term)));
    consumeIndex(g, 1);
    if (widthOfLetter(g, term) == 2) {
        Jump surrogatePairOk = notAtEndOfInput(g);
        rewindIndex(g, 1);
        APPEND(failures, MacroAssembler_jump(J));
        Jump_link(J, surrogatePairOk);
        consumeIndex(g, 1);
    }
    add32_ir(J, TrustedImm(1), R(regT1));
}
static void generatePatternCharacterGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    move_ir(J, TrustedImm(0), R(regT1));
    if (!cannotMatch(g, term->patternCharacter)) {
        JumpList failures = { 0 };
        Label loop = MacroAssembler_label(J);
        APPEND(&failures, atEndOfInput(g));
        matchOneMoreLetter(g, op, &failures);
        LINK_TO(term->quantityMaxCount == quantifyInfinite ? MacroAssembler_jump(J) : branch32_cri(J, NotEqual, R(regT1), ScriptImm((int32_t)term->quantityMaxCount)), loop);
        linkList(g, &failures);
    }
    op->reentry = MacroAssembler_label(J);
    storeToFrame(g, R(regT1), term->frameLocation + BackTrackInfo_matchAmount);
}
static void backtrackPatternCharacterGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    BacktrackingState_link(g);
    loadFromFrame(g, term->frameLocation + BackTrackInfo_matchAmount, R(regT1));
    if (term->possessive) {
        if (widthOfLetter(g, term) == 2) lshift32_ir(J, TrustedImm(1), R(regT1));
        rewindIndexByRegister(g, R(regT1));
        backtrackFallthrough(g);
        return;
    }
    backtrackTo(g, branchTest32_crr(J, Zero, R(regT1), R(regT1)));
    emitStopCheck(g);
    sub32_ir(J, TrustedImm(1), R(regT1));
    rewindIndex(g, widthOfLetter(g, term));
    LINK_TO(MacroAssembler_jump(J), op->reentry);
}
static void generatePatternCharacterNonGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    move_ir(J, TrustedImm(0), R(regT1));
    op->reentry = MacroAssembler_label(J);
    storeToFrame(g, R(regT1), op->term->frameLocation + BackTrackInfo_matchAmount);
}
static void backtrackPatternCharacterNonGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    BacktrackingState_link(g);
    loadFromFrame(g, term->frameLocation + BackTrackInfo_matchAmount, R(regT1));
    if (!cannotMatch(g, term->patternCharacter)) {
        JumpList failures = { 0 };
        emitStopCheck(g);
        APPEND(&failures, atEndOfInput(g));
        if (term->quantityMaxCount != quantifyInfinite) APPEND(&failures, branch32_cri(J, Equal, R(regT1), ScriptImm((int32_t)term->quantityMaxCount)));
        matchOneMoreLetter(g, op, &failures);
        LINK_TO(MacroAssembler_jump(J), op->reentry);
        linkList(g, &failures);
    }
    if (widthOfLetter(g, term) == 2) lshift32_ir(J, TrustedImm(1), R(regT1));
    rewindIndexByRegister(g, R(regT1));
    backtrackFallthrough(g);
}

enum { surrogateTagMask = (int32_t)0xfc00fc00, surrogatePairTags = (int32_t)0xdc00d800 };
/// lead in `lead`, trail in `result`: the letter in `result`.
static void joinPair(G *g, GPRReg lead, GPRReg result)
{
    lshift32_ir(J, TrustedImm(10), lead);
    getEffectiveAddress_xr(J, (BaseIndex){ lead, result, TimesOne, 0x10000 - (0xd800 << 10) - 0xdc00, Extend_None }, result);
    zeroExtend32ToWord_rr(J, result, result);
}
static void tryReadUnicodeChar(G *g, BaseIndex address, GPRReg resultReg)
{
    const GPRReg at = R(unicodeInputAndTrail), temp = R(unicodeAndSubpatternIdTemp);
    JumpList slowCases = { 0 }, done = { 0 };
    getEffectiveAddress_xr(J, address, at);
    load16_mr(J, (Address){ at, 0 }, resultReg);
    urshift32_rir(J, resultReg, TrustedImm(11), temp);
    APPEND(&done, branch32_cri(J, NotEqual, temp, TrustedImm(0xd800 >> 11)));
    add64_irr(J, TrustedImm(4), at, temp);
    APPEND(&slowCases, branch64_crr(J, Above, temp, R(endOfStringAddress)));
    load32_mr(J, (Address){ at, 0 }, resultReg);
    and32_irr(J, TrustedImm(surrogateTagMask), resultReg, temp);
    APPEND(&slowCases, branch32_cri(J, NotEqual, temp, TrustedImm(surrogatePairTags)));
    and32_irr(J, TrustedImm(0xffff), resultReg, temp);
    urshift32_ir(J, TrustedImm(16), resultReg);
    joinPair(g, temp, resultReg);
    APPEND(&done, MacroAssembler_jump(J));
    linkList(g, &slowCases);
    if (resultReg != R(regT0)) swap_rr(J, R(regT0), resultReg);
    Vector_append(g->arena, &g->slowReads, MacroAssembler_nearCall(J));
    if (resultReg != R(regT0)) swap_rr(J, R(regT0), resultReg);
    linkList(g, &done);
}
/// The routine behind the code that reads a letter which is no whole pair, into regT0. A trail whose lead stands in front of it is errorCodePoint: nothing matches inside of a pair.
static void generateSlowRead(G *g)
{
    const GPRReg at = R(unicodeInputAndTrail), temp = R(unicodeAndSubpatternIdTemp), result = R(regT0);
    JumpList done = { 0 };
    g->slowRead = MacroAssembler_label(J);
    load16_mr(J, (Address){ at, 0 }, result);
    and32_irr(J, TrustedImm(0xfc00), result, temp);
    APPEND(&done, branch32_cri(J, NotEqual, temp, TrustedImm(0xdc00)));
    sub64_ir(J, TrustedImm(2), at);
    APPEND(&done, branch64_crr(J, Below, at, R(input)));
    load16_mr(J, (Address){ at, 0 }, temp);
    and32_ir(J, TrustedImm(0xfc00), temp);
    APPEND(&done, branch32_cri(J, NotEqual, temp, TrustedImm(0xd800)));
    move32_ir(J, TrustedImm(errorCodePointAsInt), result);
    linkList(g, &done);
    ret(J);
}
typedef struct RoutineTask { Call *calls; uint32_t size; Label routine; } RoutineTask;
static void linkCallsOfRoutine(LinkBuffer *l, void *data)
{
    const RoutineTask *task = data;
    for (uint32_t i = 0; i < task->size; i++) LinkBuffer_link(l, task->calls[i], LinkBuffer_locationOf(l, task->routine));
}
static JIT_OPERATION_ATTRIBUTES uint64_t operationAreUCS2CanonicallyEquivalent(uint64_t a, uint64_t b) { return Yarr_areUCS2CanonicallyEquivalent((uint16_t)a, (uint16_t)b); }
static JIT_OPERATION_ATTRIBUTES uint64_t operationAreUnicodeCanonicallyEquivalent(uint64_t a, uint64_t b) { return Yarr_areUnicodeCanonicallyEquivalent((uint32_t)a, (uint32_t)b); }
/// The routine behind the code that asks whether the letters in regT0 and regT1 are the same with `i`. The answer comes in regT0, every other register stays as it is.
static void generateAreCanonicallyEquivalent(G *g)
{
    const void *operation = g->decodeSurrogatePairs ? (const void *)operationAreUnicodeCanonicallyEquivalent : (const void *)operationAreUCS2CanonicallyEquivalent;
    g->areCanonicallyEquivalent = MacroAssembler_label(J);
    emitFunctionPrologue(J);
#if YARR_X64
    static const GPRReg callerSaves[] = { X86_ecx, X86_edx, X86_esi, X86_edi, X86_r8, X86_r9, X86_r10 };
    enum { registersToSave = sizeof callerSaves / sizeof *callerSaves };
    for (int i = 0; i < registersToSave; i++) push_r(J, callerSaves[i]);
    sub64_ir(J, TrustedImm(8), stackPointerRegister);
    move_rr(J, R(regT0), X86_edi);
    move_rr(J, R(regT1), X86_esi);
    MacroAssembler_callOperation(J, operation);
    add64_ir(J, TrustedImm(8), stackPointerRegister);
    for (int i = registersToSave; i--;) pop_r(J, callerSaves[i]);
#else
    enum { registersToSave = 16 };
    for (int i = 0; i < registersToSave; i += 2) pushPair_rr(J, (GPRReg)i, (GPRReg)(i + 1));
    move_rr(J, R(regT0), 0);
    move_rr(J, R(regT1), 1);
    MacroAssembler_callOperation(J, operation);
    move_rr(J, 0, scratchRegister);
    for (int i = registersToSave; i;) i -= 2, popPair_rr(J, (GPRReg)i, (GPRReg)(i + 1));
    move_rr(J, scratchRegister, R(regT0));
    MacroAssembler_invalidateAllTempRegisters(J);
#endif
    emitFunctionEpilogue(J);
    ret(J);
}
static void addRoutineTask(G *g, Call *calls, uint32_t size, Label routine)
{
    RoutineTask task = { calls, size, routine };
    MacroAssembler_addLinkTask(J, linkCallsOfRoutine, &task, sizeof task);
}
static void tryReadUnicodeCharBackward(G *g, BaseIndex address, GPRReg resultReg)
{
    const GPRReg at = R(unicodeInputAndTrail), temp = R(unicodeAndSubpatternIdTemp);
    JumpList done = { 0 };
    getEffectiveAddress_xr(J, address, at);
    load16_mr(J, (Address){ at, 0 }, resultReg);
    urshift32_rir(J, resultReg, TrustedImm(11), temp);
    APPEND(&done, branch32_cri(J, NotEqual, temp, TrustedImm(0xd800 >> 11)));
    Jump isLeadSurrogate = branchTest32_cri(J, Zero, resultReg, TrustedImm(0x400));
    APPEND(&done, branch64_crr(J, BelowOrEqual, at, R(input)));
    load16_mr(J, (Address){ at, -2 }, temp);
    sub32_ir(J, TrustedImm(0xd800), temp);
    APPEND(&done, branch32_cri(J, AboveOrEqual, temp, TrustedImm(0x400)));
    add32_ir(J, TrustedImm(0xd800), temp);
    joinPair(g, temp, resultReg);
    APPEND(&done, MacroAssembler_jump(J));
    Jump_link(J, isLeadSurrogate);
    add64_irr(J, TrustedImm(4), at, temp);
    APPEND(&done, branch64_crr(J, Above, temp, R(endOfStringAddress)));
    load16_mr(J, (Address){ at, 2 }, temp);
    and32_ir(J, TrustedImm(0xfc00), temp);
    APPEND(&done, branch32_cri(J, NotEqual, temp, TrustedImm(0xdc00)));
    move32_ir(J, TrustedImm(errorCodePointAsInt), resultReg);
    linkList(g, &done);
}
/// firstCharacterAdditionalReadSize is 1 if the match that begins here begins with a whole pair: then the next one begins two units further.
static void initAdvanceLatch(G *g, uint32_t minimumSize)
{
    if (!g->useFirstNonBMPCharacterOptimization) return;
    Jump startIsLastUnit = { 0 };
    move_ir(J, TrustedImm(0), R(firstCharacterAdditionalReadSize));
    if (minimumSize == 1) startIsLastUnit = atEndOfInput(g);
    load32_xr(J, negativeOffsetIndexedAddress(g, minimumSize, R(regT0)), R(regT0));
    and32_ir(J, TrustedImm(surrogateTagMask), R(regT0));
    compare32_crir(J, Equal, R(regT0), TrustedImm(surrogatePairTags), R(firstCharacterAdditionalReadSize));
    if (Jump_isSet(startIsLastUnit)) Jump_link(J, startIsLastUnit);
}

#define Vector_appendList(arena, to, from) Vector_for(from, Vector_i_) Vector_append((arena), (to), (from)->data[Vector_i_])
typedef struct Letters { const uint32_t *data; uint32_t size; } Letters;
typedef struct Ranges { const CharacterRange *data; uint32_t size; } Ranges;
enum { MaximumCharacterClassSizeForBitTest = 64, minimumCharacterClassSizeForBitTable = 128, bitTableWordShift = 6, bitTableMaxLimit = 0x20000 };
static Letters lettersFrom(Letters l, uint32_t from, uint32_t to) { return (Letters){ l.data + from, to - from }; }
static Ranges rangesFrom(Ranges r, uint32_t from, uint32_t to) { return (Ranges){ r.data + from, to - from }; }
static uint32_t firstLetterFrom(const CharacterVector *v, uint32_t limit) { uint32_t i = 0; while (i < v->size && v->data[i] < limit) i++; return i; }

/// The tables of an inlined match are made on a compiler thread: they belong to no VM.
static VM *ownerOfTables(const G *g) { return g->executionMode == InlineTest ? NULL : g->vm; }
static void *copyNative(G *g, const void *data, size_t size) { return memcpy(Yarr_allocateNative(ownerOfTables(g), size), data, size); }
/// A vector that lives as long as the code: grows by one, its memory is Yarr_allocateNative()'s.
#define appendNative(g, v, item) do { \
    void *old_ = (v)->data; \
    (v)->data = Yarr_allocateNative(ownerOfTables(g), ((v)->size + 1) * sizeof *(v)->data); \
    if (old_) memcpy((void *)(v)->data, old_, (v)->size * sizeof *(v)->data), Yarr_freeNative(ownerOfTables(g), old_); \
    (v)->data[(v)->size++] = (item), (v)->capacity = (v)->size; } while (0)
static const uint8_t *addLatin1Table(G *g, const uint8_t *table)
{
    YarrBoyerMooreData *data = g->boyerMooreData;
    Vector_for(&data->latin1Tables, i) if (!memcmp(data->latin1Tables.data[i], table, 256)) return data->latin1Tables.data[i];
    appendNative(g, &data->latin1Tables, copyNative(g, table, 256));
    return Vector_last(&data->latin1Tables);
}
/// A load from table[index]: the address of the table goes into the scratch register.
static BaseIndex tableEntry(G *g, const void *table, GPRReg index, Scale scale)
{
    move_ir(J, TrustedImm((int64_t)(uintptr_t)table), scratchRegister);
    MacroAssembler_invalidateAllTempRegisters(J);
    return (BaseIndex){ scratchRegister, index, scale, 0, Extend_None };
}

static void matchCharacterClassByBitTest(G *g, GPRReg character, GPRReg scratch, JumpList *matchDest, uint32_t min, uint32_t max, uint64_t mask)
{
    int count = __builtin_popcountll(mask);
    if (count <= 4) {
        for (; mask; mask &= mask - 1) APPEND(matchDest, branch32_cri(J, Equal, character, TrustedImm((int32_t)(min + (uint32_t)__builtin_ctzll(mask)))));
        return;
    }
    sub32_rir(J, character, TrustedImm((int32_t)min), scratch);
    Jump notInVector = branch32_cri(J, Above, scratch, TrustedImm((int32_t)(max - min)));
    lshift64_irr(J, TrustedImm(1), scratch, scratch);
    APPEND(matchDest, branchTest64_cri(J, NonZero, scratch, TrustedImm((int64_t)mask)));
    Jump_link(J, notInVector);
}
static void matchCharacterClassSet(G *g, GPRReg character, GPRReg scratch, JumpList *matchDest, Letters matches)
{
    if (!matches.size) return;
    if (matches.size == 1) {
        APPEND(matchDest, branch32_cri(J, Equal, character, ScriptImm((int32_t)matches.data[0])));
        return;
    }
    uint32_t min = matches.data[0], max = matches.data[matches.size - 1];
    if (max - min < MaximumCharacterClassSizeForBitTest) {
        uint64_t mask = 0;
        for (uint32_t i = 0; i < matches.size; i++) mask |= UINT64_C(1) << (matches.data[i] - min);
        matchCharacterClassByBitTest(g, character, scratch, matchDest, min, max, mask);
        return;
    }
    uint32_t lastStart = 0;
    for (uint32_t i = 1; i < matches.size; i++) {
        if (matches.data[i] - matches.data[lastStart] < MaximumCharacterClassSizeForBitTest) continue;
        matchCharacterClassSet(g, character, scratch, matchDest, lettersFrom(matches, lastStart, i));
        lastStart = i;
    }
    matchCharacterClassSet(g, character, scratch, matchDest, lettersFrom(matches, lastStart, matches.size));
}
static void matchCharacterClassOnlyOneRange(G *g, GPRReg character, GPRReg scratch, JumpList *failMatches, CharacterRange range)
{
    sub32_rir(J, character, ScriptImm((int32_t)range.begin), scratch);
    APPEND(failMatches, branch32_cri(J, Above, scratch, TrustedImm((int32_t)(range.end - range.begin))));
}
static uint64_t maskOf(Ranges ranges, Letters matches, uint32_t min)
{
    uint64_t mask = 0;
    for (uint32_t i = 0; i < ranges.size; i++) for (uint32_t ch = ranges.data[i].begin; ch <= ranges.data[i].end; ch++) mask |= UINT64_C(1) << (ch - min);
    for (uint32_t i = 0; i < matches.size; i++) mask |= UINT64_C(1) << (matches.data[i] - min);
    return mask;
}
/// Halves the ranges. False: every path has jumped, and nothing falls through.
static bool matchCharacterClassRange(G *g, GPRReg character, GPRReg scratch, JumpList *failures, JumpList *matchDest, Ranges ranges, Letters matches, bool isTopLevel)
{
    if (ranges.size == 1 && !matches.size) {
        matchCharacterClassOnlyOneRange(g, character, scratch, failures, ranges.data[0]);
        APPEND(matchDest, MacroAssembler_jump(J));
        return false;
    }
    uint32_t min = ranges.data[0].begin, max = ranges.data[ranges.size - 1].end;
    if (matches.size) {
        if (matches.data[0] < min) min = matches.data[0];
        if (matches.data[matches.size - 1] > max) max = matches.data[matches.size - 1];
    }
    if (max - min < MaximumCharacterClassSizeForBitTest) {
        matchCharacterClassByBitTest(g, character, scratch, matchDest, min, max, maskOf(ranges, matches, min));
        return true;
    }
    uint32_t whichFirst = ranges.size >> 1, whichLast = whichFirst, lo = ranges.data[whichFirst].begin, hi = ranges.data[whichLast].end;
    while (whichLast + 1 < ranges.size && ranges.data[whichLast + 1].end - lo < MaximumCharacterClassSizeForBitTest) hi = ranges.data[++whichLast].end;
    uint32_t smallerMatchCount = 0;
    while (smallerMatchCount < matches.size && matches.data[smallerMatchCount] < lo) smallerMatchCount++;
    uint32_t higherMatchStart = smallerMatchCount;
    while (higherMatchStart < matches.size && matches.data[higherMatchStart] <= hi) higherMatchStart++;
    Letters smaller = lettersFrom(matches, 0, smallerMatchCount), higher = lettersFrom(matches, higherMatchStart, matches.size);
    if (whichFirst || smaller.size) {
        Jump loOrAbove = branch32_cri(J, GreaterThanOrEqual, character, ScriptImm((int32_t)lo));
        bool fallsThrough = true;
        if (whichFirst) fallsThrough = matchCharacterClassRange(g, character, scratch, failures, matchDest, rangesFrom(ranges, 0, whichFirst), smaller, false);
        else matchCharacterClassSet(g, character, scratch, matchDest, smaller);
        if (fallsThrough) APPEND(failures, MacroAssembler_jump(J));
        Jump_link(J, loOrAbove);
    } else APPEND(failures, branch32_cri(J, LessThan, character, ScriptImm((int32_t)lo)));
    if (whichFirst != whichLast)
        matchCharacterClassByBitTest(g, character, scratch, matchDest, lo, hi, maskOf(rangesFrom(ranges, whichFirst, whichLast + 1), lettersFrom(matches, smallerMatchCount, higherMatchStart), lo));
    else APPEND(matchDest, branch32_cri(J, LessThanOrEqual, character, ScriptImm((int32_t)hi)));
    if (whichLast + 1 < ranges.size) {
        if (matchCharacterClassRange(g, character, scratch, failures, matchDest, rangesFrom(ranges, whichLast + 1, ranges.size), higher, false)) APPEND(failures, MacroAssembler_jump(J));
    } else if (higher.size) {
        matchCharacterClassSet(g, character, scratch, matchDest, higher);
        if (!isTopLevel) APPEND(failures, MacroAssembler_jump(J));
    }
    return true;
}
static void matchCharacterClassRangeOrSet(G *g, GPRReg character, GPRReg scratch, JumpList *matchDest, Ranges ranges, Letters matches)
{
    if (!ranges.size) {
        matchCharacterClassSet(g, character, scratch, matchDest, matches);
        return;
    }
    JumpList failures = { 0 };
    matchCharacterClassRange(g, character, scratch, &failures, matchDest, ranges, matches, true);
    linkList(g, &failures);
}

static CharacterClassBitTable *newBitTable(G *g, const CharacterClass *c)
{
    uint64_t *bits = Arena_allocate(g->arena, bitTableMaxLimit / 8), *words = Arena_allocate(g->arena, bitTableMaxLimit / 8);
    uint16_t *indices = Arena_allocate(g->arena, (bitTableMaxLimit >> bitTableWordShift) * sizeof *indices);
    memset(bits, 0, bitTableMaxLimit / 8);
#define ADD_RANGE(begin, end) for (uint32_t ch = (begin), last = (end) < bitTableMaxLimit ? (end) : bitTableMaxLimit - 1; ch <= last; ch++) bits[ch >> 6] |= UINT64_C(1) << (ch & 63)
    Vector_for(&c->matches8, i) ADD_RANGE(c->matches8.data[i], c->matches8.data[i]);
    Vector_for(&c->matches32, i) ADD_RANGE(c->matches32.data[i], c->matches32.data[i]);
    Vector_for(&c->ranges8, i) ADD_RANGE(c->ranges8.data[i].begin, c->ranges8.data[i].end);
    Vector_for(&c->ranges32, i) ADD_RANGE(c->ranges32.data[i].begin, c->ranges32.data[i].end);
#undef ADD_RANGE
    uint32_t used = bitTableMaxLimit >> bitTableWordShift, count = 0;
    while (used && !bits[used - 1]) used--;
    for (uint32_t i = 0; i < used; i++) {
        uint32_t k = 0;
        while (k < count && words[k] != bits[i]) k++;
        if (k == count) words[count++] = bits[i];
        indices[i] = (uint16_t)k;
    }
    Vector_for(&g->codeBlock->characterClassBitTables, i) {
        CharacterClassBitTable *t = g->codeBlock->characterClassBitTables.data[i];
        if (t->limit == used << bitTableWordShift && t->numberOfWords == count && !memcmp(t->words, words, count * 8) && !memcmp(t->wordIndices, indices, used * 2)) return t;
    }
    CharacterClassBitTable *table = Yarr_allocateNative(g->vm, sizeof *table + count * 8 + used * 2);
    uint64_t *ownWords = (uint64_t *)(table + 1);
    memcpy(ownWords, words, count * 8);
    memcpy(ownWords + count, indices, used * 2);
    *table = (CharacterClassBitTable){ used << bitTableWordShift, count, (const uint16_t *)(ownWords + count), ownWords };
    appendNative(g, &g->codeBlock->characterClassBitTables, table);
    return table;
}
static const CharacterClassBitTable *bitTableFor(G *g, const CharacterClass *c)
{
    if (g->charSize == Char8 || !g->codeBlock) return NULL;
    uint32_t coveredEntries = c->matches8.size + c->ranges8.size + firstLetterFrom(&c->matches32, bitTableMaxLimit), i = 0;
    while (i < c->ranges32.size && c->ranges32.data[i].begin < bitTableMaxLimit) i++;
    return coveredEntries + i < minimumCharacterClassSizeForBitTable ? NULL : newBitTable(g, c);
}
static void matchCharacterClassBitTable(G *g, GPRReg character, GPRReg scratch, MatchTargets t, const CharacterClass *c, const CharacterClassBitTable *table)
{
    uint32_t limit = table->limit, firstMatch = firstLetterFrom(&c->matches32, limit), firstRange = 0;
    while (firstRange < c->ranges32.size && c->ranges32.data[firstRange].end < limit) firstRange++;
    bool hasEntriesAboveTable = g->decodeSurrogatePairs && (firstMatch < c->matches32.size || firstRange < c->ranges32.size);
    urshift32_rir(J, character, TrustedImm(bitTableWordShift), scratch);
    Jump aboveTable = { 0 };
    if (g->decodeSurrogatePairs || limit <= 0xffff) aboveTable = branch32_cri(J, AboveOrEqual, scratch, TrustedImm((int32_t)(limit >> bitTableWordShift)));
    load16_xr(J, tableEntry(g, table->wordIndices, scratch, TimesTwo), scratch);
    load64_xr(J, tableEntry(g, table->words, scratch, TimesEight), scratch);
    bool wantsFailure = !hasEntriesAboveTable && t.failed;
#if YARR_X64
    Jump tested = branchTestBit64_crr(J, wantsFailure ? Zero : NonZero, scratch, character);
#else
    urshift64_rr(J, character, scratch);
    Jump tested = branchTest64_cri(J, wantsFailure ? Zero : NonZero, scratch, TrustedImm(1));
#endif
    if (wantsFailure) {
        APPEND(t.failed, aboveTable);
        APPEND(t.failed, tested);
        return;
    }
    APPEND(t.succeeded, tested);
    if (!hasEntriesAboveTable) {
        if (Jump_isSet(aboveTable)) Jump_link(J, aboveTable);
        return;
    }
    Jump notInTable = MacroAssembler_jump(J);
    Jump_link(J, aboveTable);
    matchCharacterClassRangeOrSet(g, character, scratch, t.succeeded, (Ranges){ c->ranges32.data + firstRange, c->ranges32.size - firstRange }, (Letters){ c->matches32.data + firstMatch, c->matches32.size - firstMatch });
    if (t.failed) APPEND(t.failed, notInTable);
    else Jump_link(J, notInTable);
}
static void matchCharacterClassMatchesAndRanges(G *g, GPRReg character, GPRReg scratch, MatchTargets t, const CharacterClass *c)
{
    if (c->latin1Table && (g->charSize == Char8 || (!c->matches32.size && !c->ranges32.size))) {
        const uint8_t *table = addLatin1Table(g, c->latin1Table);
        Jump isHigh = { 0 };
        if (g->charSize != Char8) isHigh = branch32_cri(J, AboveOrEqual, character, TrustedImm(0x100));
        Jump tested = branchTest8_cxi(J, t.failed ? Zero : NonZero, tableEntry(g, table, character, TimesOne), TrustedImm(-1));
        APPEND(t.failed ? t.failed : t.succeeded, tested);
        if (t.failed) APPEND(t.failed, isHigh);
        else if (Jump_isSet(isHigh)) Jump_link(J, isHigh);
        return;
    }
    const CharacterClassBitTable *table = bitTableFor(g, c);
    if (table) {
        matchCharacterClassBitTable(g, character, scratch, t, c, table);
        return;
    }
    CharacterVector matches = { 0 };
    CharacterRangeVector ranges = { 0 };
    Vector_appendList(g->arena, &matches, &c->matches8);
    Vector_appendList(g->arena, &ranges, &c->ranges8);
    if (g->charSize != Char8) {
        Vector_appendList(g->arena, &matches, &c->matches32);
        Vector_appendList(g->arena, &ranges, &c->ranges32);
    }
    if (!ranges.size && !matches.size && t.failed) {
        APPEND(t.failed, MacroAssembler_jump(J));
        return;
    }
    matchCharacterClassRangeOrSet(g, character, scratch, t.succeeded, (Ranges){ ranges.data, ranges.size }, (Letters){ matches.data, matches.size });
}
static bool hasOnlyNonSurrogateBMPCharacters(const CharacterClass *c)
{
    if (c->strings.size) return false;
    Vector_for(&c->matches32, i) if (!isBMP(c->matches32.data[i]) || isSurrogate(c->matches32.data[i])) return false;
    Vector_for(&c->ranges32, i) if (!isBMP(c->ranges32.data[i].end) || (c->ranges32.data[i].begin <= 0xdfff && c->ranges32.data[i].end >= 0xd800)) return false;
    return !c->anyCharacter;
}
static bool shouldReadRawCodeUnitForCharacterClassTerm(const G *g, const PatternTerm *term) { return !g->decodeSurrogatePairs || (!term->invert && hasOnlyNonSurrogateBMPCharacters(term->characterClass)); }
/// `readRaw`: the letter is one unit of the text, so a table of 65,536 bytes may be asked.
static void matchCharacterClass(G *g, GPRReg character, GPRReg scratch, MatchTargets t, const CharacterClass *c, bool readRaw)
{
    if (!c->table || !readRaw) {
        matchCharacterClassMatchesAndRanges(g, character, scratch, t, c);
        return;
    }
    APPEND(t.failed ? t.failed : t.succeeded, branchTest8_cxi(J, (t.failed != NULL) == c->tableInverted ? NonZero : Zero, tableEntry(g, c->table, character, TimesOne), TrustedImm(-1)));
}
static void matchCharacterClassTermInner(G *g, const PatternTerm *term, JumpList *failures, GPRReg character, GPRReg scratch)
{
    const CharacterClass *c = term->characterClass;
    bool readRaw = shouldReadRawCodeUnitForCharacterClassTerm(g, term);
    if (g->decodeSurrogatePairs && (term->invert || c->anyCharacter)) APPEND(failures, branch32_cri(J, Equal, character, TrustedImm(errorCodePointAsInt)));
    if (term->invert) matchCharacterClass(g, character, scratch, (MatchTargets){ .succeeded = failures }, c, readRaw);
    else if (!c->matches8.size && !c->matches32.size && c->ranges8.size + c->ranges32.size == 1) {
        if (g->charSize == Char8 && !c->ranges8.size) APPEND(failures, MacroAssembler_jump(J));
        else matchCharacterClassOnlyOneRange(g, character, scratch, failures, c->ranges8.size ? c->ranges8.data[0] : c->ranges32.data[0]);
    } else if (!c->anyCharacter) {
        JumpList matchDest = { 0 };
        matchCharacterClass(g, character, scratch, (MatchTargets){ &matchDest, failures, MatchSuccessFallThrough }, c, readRaw);
        if (matchDest.size) APPEND(failures, MacroAssembler_jump(J));
        linkList(g, &matchDest);
    }
}
static bool isFixedWidthCharacterClass(const PatternTerm *term) { return CharacterClass_hasOneCharacterSize(term->characterClass) && !term->invert; }
static uint32_t unitsOfClass(const G *g, const PatternTerm *term) { return g->decodeSurrogatePairs && CharacterClass_hasNonBMPCharacters(term->characterClass) ? 2 : 1; }
/// The index goes behind the letter that was read. `failuresAfterIncrementingIndex`: the text ends inside of a pair, and the index is one too far.
static void advanceIndexAfterCharacterClassTermMatch(G *g, const PatternTerm *term, JumpList *failuresAfterIncrementingIndex, GPRReg character)
{
    consumeIndex(g, 1);
    if (!g->decodeSurrogatePairs || (isFixedWidthCharacterClass(term) && unitsOfClass(g, term) == 1)) return;
    Jump isBMPChar = { 0 };
    if (!isFixedWidthCharacterClass(term)) isBMPChar = branch32_cri(J, LessThan, character, TrustedImm(0x10000));
    APPEND(failuresAfterIncrementingIndex, atEndOfInput(g));
    consumeIndex(g, 1);
    if (Jump_isSet(isBMPChar)) Jump_link(J, isBMPChar);
}
static void readCharacterForCharacterClassTermFrom(G *g, uint32_t offset, GPRReg resultReg, GPRReg indexReg, const PatternTerm *term)
{
    if (shouldReadRawCodeUnitForCharacterClassTerm(g, term)) readCharacterRawFrom(g, offset, resultReg, indexReg);
    else readCharacterFrom(g, offset, resultReg, indexReg);
}

static uint32_t leadOf(uint32_t ch) { return 0xd7c0 + (ch >> 10); }
static uint32_t trailOf(uint32_t ch) { return 0xdc00 | (ch & 0x3ff); }
/// The lead that all letters of the class have in common, or 0.
static uint32_t sharedLeadSurrogate(const CharacterClass *c)
{
    uint32_t common = 0;
    if (c->characterWidths != CharacterClassWidths_HasNonBMPChars || c->strings.size) return 0;
    Vector_for(&c->matches32, i) {
        uint32_t lead = leadOf(c->matches32.data[i]);
        if (common && lead != common) return 0;
        common = lead;
    }
    Vector_for(&c->ranges32, i) {
        uint32_t lead = leadOf(c->ranges32.data[i].begin);
        if (lead != leadOf(c->ranges32.data[i].end) || (common && lead != common)) return 0;
        common = lead;
    }
    return common;
}
static void readSurrogatePairAndMatchTrailForSharedLead(G *g, uint32_t offset, GPRReg character, GPRReg scratch, GPRReg indexReg, uint32_t sharedLead, const CharacterClass *c, JumpList *failures)
{
    load32_xr(J, negativeOffsetIndexedAddressFrom(g, offset, character, indexReg), character);
    if (!c->ranges32.size) {
        JumpList matchDest = { 0 };
        Vector_for(&c->matches32, i) {
            Imm expected = ScriptImm((int32_t)(trailOf(c->matches32.data[i]) << 16 | sharedLead));
            if (i + 1 < c->matches32.size) APPEND(&matchDest, branch32_cri(J, Equal, character, expected));
            else APPEND(failures, branch32_cri(J, NotEqual, character, expected));
        }
        linkList(g, &matchDest);
        return;
    }
    CharacterVector trails = { 0 };
    CharacterRangeVector ranges = { 0 };
    Vector_for(&c->matches32, i) Vector_append(g->arena, &trails, trailOf(c->matches32.data[i]));
    Vector_for(&c->ranges32, i) Vector_append(g->arena, &ranges, (CharacterRange){ trailOf(c->ranges32.data[i].begin), trailOf(c->ranges32.data[i].end) });
    zeroExtend16To32_rr(J, character, scratch);
    APPEND(failures, branch32_cri(J, NotEqual, scratch, TrustedImm((int32_t)sharedLead)));
    urshift32_ir(J, TrustedImm(16), character);
    if (!trails.size && ranges.size == 1) {
        matchCharacterClassOnlyOneRange(g, character, scratch, failures, ranges.data[0]);
        return;
    }
    JumpList matchDest = { 0 };
    matchCharacterClassRangeOrSet(g, character, scratch, &matchDest, (Ranges){ ranges.data, ranges.size }, (Letters){ trails.data, trails.size });
    APPEND(failures, MacroAssembler_jump(J));
    linkList(g, &matchDest);
}

static void generateCharacterClassOnce(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    uint32_t offset = op->checkedOffset - term->inputPosition, sharedLead = 0;
    if (g->decodeSurrogatePairs) {
        APPEND(&op->jumps, jumpIfNoAvailableInput(g, 0));
        storeToFrame(g, R(index), term->frameLocation + BackTrackInfo_begin);
        if (!term->invert && g->direction == Match_Forward) sharedLead = sharedLeadSurrogate(term->characterClass);
    }
    if (sharedLead) {
        readSurrogatePairAndMatchTrailForSharedLead(g, offset, R(regT0), R(regT1), R(index), sharedLead, term->characterClass, &op->jumps);
        return;
    }
    readCharacterForCharacterClassTermFrom(g, offset, R(regT0), R(index), term);
    matchCharacterClassTermInner(g, term, &op->jumps, R(regT0), R(regT1));
    if (!g->decodeSurrogatePairs || isFixedWidthCharacterClass(term)) return;
    Jump isBMPChar = branch32_cri(J, LessThan, R(regT0), TrustedImm(0x10000));
    APPEND(&op->jumps, atEndOfInput(g));
    consumeIndex(g, 1);
    Jump_link(J, isBMPChar);
}
static void backtrackCharacterClassOnce(G *g, uint32_t opIndex)
{
    if (g->decodeSurrogatePairs) {
        const PatternTerm *before = opIndex && g->ops.data[opIndex - 1].op == Op_Term ? g->ops.data[opIndex - 1].term : NULL;
        bool earlierRestores = before && before->type == Term_CharacterClass && before->quantityType == Quantifier_FixedCount && (before->quantityMaxCount == 1 || !isFixedWidthCharacterClass(before));
        BacktrackingState_link(g);
        if (!earlierRestores) loadFromFrame(g, g->ops.data[opIndex].term->frameLocation + BackTrackInfo_begin, R(index));
        backtrackFallthrough(g);
    }
    backtrackTermDefault(g, opIndex);
}
static void generateCharacterClassFixed(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    const GPRReg character = R(regT0), countRegister = R(regT1), scratch = R(regT2);
    const bool isFixedWidth = isFixedWidthCharacterClass(term);
    g->usesT2 = true;
    if (g->decodeSurrogatePairs) {
        if (!isFixedWidth) storeToFrame(g, R(index), term->frameLocation + BackTrackInfo_begin);
        APPEND(&op->jumps, jumpIfNoAvailableInput(g, 0));
    }
    bool nonBMPOnly = g->decodeSurrogatePairs && !term->invert && term->characterClass->characterWidths == CharacterClassWidths_HasNonBMPChars;
    uint32_t scaledMaxCount = term->quantityMaxCount * (nonBMPOnly ? 2 : 1), offset = op->checkedOffset - term->inputPosition - scaledMaxCount;
    uint32_t sharedLead = nonBMPOnly && g->direction == Match_Forward ? sharedLeadSurrogate(term->characterClass) : 0;
    positionFromIndex(g, scaledMaxCount, countRegister);
    Label loop = MacroAssembler_label(J);
    if (sharedLead) {
        readSurrogatePairAndMatchTrailForSharedLead(g, offset, character, scratch, countRegister, sharedLead, term->characterClass, &op->jumps);
        advanceBy(g, countRegister, 2);
    } else {
        readCharacterForCharacterClassTermFrom(g, offset, character, countRegister, term);
        matchCharacterClassTermInner(g, term, &op->jumps, character, scratch);
        advanceBy(g, countRegister, isFixedWidth ? (int32_t)unitsOfClass(g, term) : 1);
        if (g->decodeSurrogatePairs && !isFixedWidth) {
            Jump isBMPChar = branch32_cri(J, LessThan, character, TrustedImm(0x10000));
            APPEND(&op->jumps, atEndOfInput(g));
            advanceBy(g, countRegister, 1);
            consumeIndex(g, 1);
            Jump_link(J, isBMPChar);
        }
    }
    LINK_TO(branch32_crr(J, NotEqual, countRegister, R(index)), loop);
}
static void backtrackCharacterClassFixed(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    if (!g->decodeSurrogatePairs || isFixedWidthCharacterClass(op->term)) {
        backtrackTermDefault(g, opIndex);
        return;
    }
    BacktrackingState_link(g);
    linkList(g, &op->jumps);
    loadFromFrame(g, op->term->frameLocation + BackTrackInfo_begin, R(index));
    backtrackFallthrough(g);
}
static void generateCharacterClassGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    const GPRReg character = R(regT0), countRegister = R(regT1), scratch = R(regT2);
    uint32_t offset = op->checkedOffset - term->inputPosition, sharedLead = 0;
    JumpList failures = { 0 }, failuresDecrementIndex = { 0 };
    g->usesT2 = true;
    if (g->decodeSurrogatePairs && !isFixedWidthCharacterClass(term)) storeToFrame(g, R(index), term->frameLocation + BackTrackInfo_begin);
    move_ir(J, TrustedImm(0), countRegister);
    if (g->decodeSurrogatePairs && !term->invert && g->direction == Match_Forward) sharedLead = sharedLeadSurrogate(term->characterClass);
    Label loop = MacroAssembler_label(J);
    if (sharedLead) {
        add32_irr(J, TrustedImm(2), R(index), scratch);
        APPEND(&failures, branch32_crr(J, Above, scratch, R(length)));
        readSurrogatePairAndMatchTrailForSharedLead(g, offset, character, scratch, R(index), sharedLead, term->characterClass, &failures);
        consumeIndex(g, 2);
    } else {
        APPEND(&failures, atEndOfInput(g));
        readCharacterForCharacterClassTermFrom(g, offset, character, R(index), term);
        matchCharacterClassTermInner(g, term, &failures, character, scratch);
        advanceIndexAfterCharacterClassTermMatch(g, term, &failuresDecrementIndex, character);
    }
    add32_ir(J, TrustedImm(1), countRegister);
    LINK_TO(term->quantityMaxCount == quantifyInfinite ? MacroAssembler_jump(J) : branch32_cri(J, NotEqual, countRegister, ScriptImm((int32_t)term->quantityMaxCount)), loop);
    if (failuresDecrementIndex.size) {
        if (term->quantityMaxCount != quantifyInfinite) APPEND(&failures, MacroAssembler_jump(J));
        linkList(g, &failuresDecrementIndex);
        rewindIndex(g, 1);
    }
    linkList(g, &failures);
    op->reentry = MacroAssembler_label(J);
    storeToFrame(g, countRegister, term->frameLocation + BackTrackInfo_matchAmount);
}
static void backtrackCharacterClassGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    const GPRReg character = R(regT0), countRegister = R(regT1);
    BacktrackingState_link(g);
    loadFromFrame(g, term->frameLocation + BackTrackInfo_matchAmount, countRegister);
    if (term->possessive && (!g->decodeSurrogatePairs || isFixedWidthCharacterClass(term))) {
        if (unitsOfClass(g, term) == 2) lshift32_ir(J, TrustedImm(1), countRegister);
        rewindIndexByRegister(g, countRegister);
        backtrackFallthrough(g);
        return;
    }
    backtrackTo(g, branchTest32_crr(J, Zero, countRegister, countRegister));
    emitStopCheck(g);
    sub32_ir(J, TrustedImm(1), countRegister);
    if (!g->decodeSurrogatePairs || isFixedWidthCharacterClass(term)) rewindIndex(g, unitsOfClass(g, term));
    else {
        Jump backtrackToBegin = branchTest32_crr(J, Zero, countRegister, countRegister);
        load32_xr(J, negativeOffsetIndexedAddress(g, op->checkedOffset - term->inputPosition + (g->direction == Match_Backward ? 1 : 2), character), character);
        and32_ir(J, TrustedImm((int32_t)0xfc00fc00), character);
        compare32_crir(J, Equal, character, TrustedImm((int32_t)0xdc00d800), character);
        add32_ir(J, TrustedImm(1), character);
        rewindIndexByRegister(g, character);
        LINK_TO(MacroAssembler_jump(J), op->reentry);
        Jump_link(J, backtrackToBegin);
        loadFromFrame(g, term->frameLocation + BackTrackInfo_begin, R(index));
    }
    LINK_TO(MacroAssembler_jump(J), op->reentry);
}
static void generateCharacterClassNonGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    move_ir(J, TrustedImm(0), R(regT1));
    if (g->decodeSurrogatePairs) storeToFrame(g, R(index), op->term->frameLocation + BackTrackInfo_begin);
    op->reentry = MacroAssembler_label(J);
    storeToFrame(g, R(regT1), op->term->frameLocation + BackTrackInfo_matchAmount);
}
static void backtrackCharacterClassNonGreedy(G *g, uint32_t opIndex)
{
    YarrOp *op = &g->ops.data[opIndex];
    const PatternTerm *term = op->term;
    const GPRReg character = R(regT0), countRegister = R(regT1), scratch = R(regT2);
    JumpList failures = { 0 }, failuresDecrementIndex = { 0 };
    g->usesT2 = true;
    BacktrackingState_link(g);
    loadFromFrame(g, term->frameLocation + BackTrackInfo_matchAmount, countRegister);
    emitStopCheck(g);
    APPEND(&failures, atEndOfInput(g));
    APPEND(&failures, branch32_cri(J, Equal, countRegister, ScriptImm((int32_t)term->quantityMaxCount)));
    readCharacterForCharacterClassTermFrom(g, op->checkedOffset - term->inputPosition, character, R(index), term);
    matchCharacterClassTermInner(g, term, &failures, character, scratch);
    advanceIndexAfterCharacterClassTermMatch(g, term, &failuresDecrementIndex, character);
    add32_ir(J, TrustedImm(1), countRegister);
    LINK_TO(MacroAssembler_jump(J), op->reentry);
    if (failuresDecrementIndex.size) {
        linkList(g, &failuresDecrementIndex);
        rewindIndex(g, 1);
    }
    linkList(g, &failures);
    if (g->decodeSurrogatePairs) loadFromFrame(g, term->frameLocation + BackTrackInfo_begin, R(index));
    else rewindIndexByRegister(g, countRegister);
    backtrackFallthrough(g);
}

static bool canBeAtStartOfInput(const G *g, const YarrOp *op) { return g->direction == Match_Backward ? op->term->inputPosition == op->checkedOffset : !op->term->inputPosition; }
static bool canBeAtEndOfInput(const G *g, const YarrOp *op) { return g->direction == Match_Backward ? !op->term->inputPosition : op->term->inputPosition == op->checkedOffset; }
static Jump branchIfAtStartOfInput(G *g, const YarrOp *op, RelationalCondition cond)
{
    return branch32_cri(J, cond, R(index), g->direction == Match_Backward ? TrustedImm(0) : ScriptImm((int32_t)op->checkedOffset));
}
static Jump branchIfAtEndOfInput(G *g, const YarrOp *op, GPRReg scratch, RelationalCondition cond)
{
    if (g->direction != Match_Backward) return branch32_crr(J, cond, R(index), R(length));
    add32_irr(J, ScriptImm((int32_t)op->checkedOffset), R(index), scratch);
    return branch32_crr(J, cond, scratch, R(length));
}
static uint32_t offsetOfCharacterBefore(const G *g, const YarrOp *op) { return op->checkedOffset - op->term->inputPosition + (g->direction == Match_Backward ? 0 : 1); }
static uint32_t offsetOfCharacterAfter(const G *g, const YarrOp *op) { return op->checkedOffset - op->term->inputPosition + (g->direction == Match_Backward ? 1 : 0); }
/// Jumps to `matchDest` if the letter in regT0 is one of the class, and falls through otherwise.
static void matchSharedClass(G *g, JumpList *matchDest, SharedCharacterClass which)
{
    matchCharacterClass(g, R(regT0), R(regT1), (MatchTargets){ .succeeded = matchDest }, Yarr_sharedCharacterClass(which), !g->decodeSurrogatePairs);
}
static void failUnlessNewline(G *g, YarrOp *op, uint32_t offset, JumpList *matchDest)
{
    readCharacter(g, offset, R(regT0));
    matchSharedClass(g, matchDest, SharedCharacterClass_newline);
    APPEND(&op->jumps, MacroAssembler_jump(J));
    linkList(g, matchDest);
}
static void generateAssertionBOI(G *g, YarrOp *op)
{
    APPEND(&op->jumps, canBeAtStartOfInput(g, op) ? branchIfAtStartOfInput(g, op, NotEqual) : MacroAssembler_jump(J));
}
static void generateAssertionBOL(G *g, YarrOp *op)
{
    if (!(op->term->currentFlags & YarrFlag_Multiline)) {
        generateAssertionBOI(g, op);
        return;
    }
    JumpList matchDest = { 0 };
    if (canBeAtStartOfInput(g, op)) APPEND(&matchDest, branchIfAtStartOfInput(g, op, Equal));
    failUnlessNewline(g, op, offsetOfCharacterBefore(g, op), &matchDest);
}
static void generateEndOfInput(G *g, YarrOp *op)
{
    APPEND(&op->jumps, canBeAtEndOfInput(g, op) ? branchIfAtEndOfInput(g, op, R(regT1), NotEqual) : MacroAssembler_jump(J));
}
static void generateAssertionEOL(G *g, YarrOp *op)
{
    if (!(op->term->currentFlags & YarrFlag_Multiline)) {
        generateEndOfInput(g, op);
        return;
    }
    JumpList matchDest = { 0 };
    if (canBeAtEndOfInput(g, op)) APPEND(&matchDest, branchIfAtEndOfInput(g, op, R(regT1), Equal));
    failUnlessNewline(g, op, offsetOfCharacterAfter(g, op), &matchDest);
}
static Jump indexIsNotBeforeEnd(G *g, RelationalCondition cond, uint32_t count)
{
    sub32_rir(J, R(length), TrustedImm((int32_t)count), R(regT1));
    return branch32_crr(J, cond, R(index), R(regT1));
}
/// With an optional line terminator: the end of the text, or in front of the one line terminator (CR LF counts as one) that ends it.
static void generateAssertionEOI(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    if (!term->withOptionalLineTerminator) {
        generateEndOfInput(g, op);
        return;
    }
    const uint32_t checkedBehind = op->checkedOffset - term->inputPosition;
    const GPRReg character = R(regT0), scratch = R(regT1);
    JumpList success = { 0 }, isLineTerminator = { 0 };
    if (!checkedBehind) APPEND(&success, atEndOfInput(g));
    failUnlessNewline(g, op, checkedBehind, &isLineTerminator);
    if (!checkedBehind) APPEND(&success, indexIsNotBeforeEnd(g, Equal, 1));
    else if (checkedBehind == 1) APPEND(&success, atEndOfInput(g));
    Jump isCR = branch32_cri(J, Equal, character, TrustedImm('\r'));
    APPEND(&op->jumps, MacroAssembler_jump(J));
    Jump_link(J, isCR);
    if (checkedBehind > 2) APPEND(&op->jumps, MacroAssembler_jump(J));
    else {
        if (checkedBehind == 2) APPEND(&op->jumps, notAtEndOfInput(g));
        else APPEND(&op->jumps, indexIsNotBeforeEnd(g, NotEqual, 2 - checkedBehind));
        if (!checkedBehind) {
            add32_irr(J, TrustedImm(1), R(index), scratch);
            readCharacterFrom(g, 0, character, scratch);
        } else readCharacter(g, checkedBehind - 1, character);
        APPEND(&op->jumps, branch32_cri(J, NotEqual, character, TrustedImm('\n')));
    }
    linkList(g, &success);
}
static SharedCharacterClass wordcharClass(const G *g, const PatternTerm *term)
{
    bool eitherUnicode = g->pattern->flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets);
    return eitherUnicode && ignoresCase(term) ? SharedCharacterClass_wordUnicodeIgnoreCaseChar : SharedCharacterClass_wordchar;
}
/// Falls through as well if the next letter is not of a word.
static void matchAssertionWordchar(G *g, const YarrOp *op, JumpList *nextIsWordChar, JumpList *nextIsNotWordChar)
{
    if (canBeAtEndOfInput(g, op)) APPEND(nextIsNotWordChar, branchIfAtEndOfInput(g, op, R(regT1), Equal));
    readCharacter(g, offsetOfCharacterAfter(g, op), R(regT0));
    matchSharedClass(g, nextIsWordChar, wordcharClass(g, op->term));
}
static void generateAssertionWordBoundary(G *g, YarrOp *op)
{
    const bool invert = op->term->invert;
    JumpList atBegin = { 0 }, previousIsWordChar = { 0 }, succeeded = { 0 }, failed = { 0 };
    if (canBeAtStartOfInput(g, op)) APPEND(&atBegin, branchIfAtStartOfInput(g, op, Equal));
    readCharacter(g, offsetOfCharacterBefore(g, op), R(regT0));
    matchSharedClass(g, &previousIsWordChar, wordcharClass(g, op->term));
    linkList(g, &atBegin);
    matchAssertionWordchar(g, op, invert ? &failed : &succeeded, invert ? &succeeded : &failed);
    APPEND(invert ? &succeeded : &failed, MacroAssembler_jump(J));
    linkList(g, &previousIsWordChar);
    matchAssertionWordchar(g, op, invert ? &succeeded : &failed, invert ? &failed : &succeeded);
    if (invert) APPEND(&failed, MacroAssembler_jump(J));
    appendList(g, &op->jumps, &failed);
    linkList(g, &succeeded);
}

static void loadSubPatternAddress(G *g, GPRReg id, GPRReg address)
{
    Address base = subpatternBase(g);
    getEffectiveAddress_xr(J, (BaseIndex){ base.base, id, TimesEight, base.offset, Extend_None }, address);
}
/// The number of the group whose places a reference reads: fixed, or for a name that several groups have in a register, 0 if none of them has matched.
typedef struct ReferredGroup { uint32_t subpatternId, duplicateNamedGroupId; GPRReg idRegister; } ReferredGroup;
static void loadIdOfDuplicateName(G *g, const ReferredGroup *group) { load32_mr(J, duplicateNamedGroupAddress(g, group->duplicateNamedGroupId), group->idRegister); }
static void loadSubPattern(G *g, const ReferredGroup *group, GPRReg start, GPRReg end)
{
    if (!group->duplicateNamedGroupId) {
        loadPair32_mrr(J, subpatternStartAddress(g, group->subpatternId), start, end);
        return;
    }
    loadSubPatternAddress(g, group->idRegister, end);
    loadPair32_mrr(J, (Address){ end, 0 }, start, end);
}
static void loadSubPatternAgain(G *g, const ReferredGroup *group, GPRReg start, GPRReg end)
{
    if (group->duplicateNamedGroupId && g->decodeSurrogatePairs) loadIdOfDuplicateName(g, group);
    loadSubPattern(g, group, start, end);
}
static void canonicalizeLatin1(G *g, GPRReg character) { load16_xr(J, tableEntry(g, latin1CanonicalizationTable, character, TimesTwo), character); }
static void compareIgnoringCase(G *g, JumpList *characterMatchFails, GPRReg character, GPRReg patternCharacter)
{
    JumpList charactersMatch = { 0 }, notASCII = { 0 };
    const bool isWide = g->charSize != Char8;
    if (g->decodeSurrogatePairs) {
        APPEND(characterMatchFails, branch32_cri(J, Equal, character, TrustedImm(errorCodePointAsInt)));
        APPEND(characterMatchFails, branch32_cri(J, Equal, patternCharacter, TrustedImm(errorCodePointAsInt)));
    }
    APPEND(&charactersMatch, branch32_crr(J, Equal, character, patternCharacter));
    if (isWide) {
        APPEND(&notASCII, branch32_cri(J, GreaterThan, character, TrustedImm(127)));
        APPEND(&notASCII, branch32_cri(J, GreaterThan, patternCharacter, TrustedImm(127)));
    }
    canonicalizeLatin1(g, character);
    canonicalizeLatin1(g, patternCharacter);
    APPEND(characterMatchFails, branch32_crr(J, NotEqual, character, patternCharacter));
    if (isWide) {
        APPEND(&charactersMatch, MacroAssembler_jump(J));
        linkList(g, &notASCII);
        Vector_append(g->arena, &g->equivalenceCalls, MacroAssembler_nearCall(J));
        APPEND(characterMatchFails, branchTest32_crr(J, Zero, character, character));
    }
    linkList(g, &charactersMatch);
}
/// Compares the text of the group with the text at the index, letter by letter. `patternIndex` begins at the first letter of the group, `patternCharacter` is free.
static void matchBackreference(G *g, const YarrOp *op, const ReferredGroup *group, JumpList *characterMatchFails, GPRReg character, GPRReg patternIndex, GPRReg patternCharacter)
{
    const PatternTerm *term = op->term;
    Label loop = MacroAssembler_label(J);
    if (g->decodeSurrogatePairs) {
        readCharacterFrom(g, 0, character, patternIndex);
        move_rr(J, character, patternCharacter);
    } else readCharacterFrom(g, 0, patternCharacter, patternIndex);
    readCharacter(g, op->checkedOffset - term->inputPosition, character);
    if (ignoresCase(term)) compareIgnoringCase(g, characterMatchFails, character, patternCharacter);
    else {
        if (g->decodeSurrogatePairs) APPEND(characterMatchFails, branch32_cri(J, Equal, character, TrustedImm(errorCodePointAsInt)));
        APPEND(characterMatchFails, branch32_crr(J, NotEqual, character, patternCharacter));
    }
    consumeIndex(g, 1);
    advanceBy(g, patternIndex, 1);
    if (g->decodeSurrogatePairs) {
        Jump isBMPChar = branch32_cri(J, LessThan, patternCharacter, TrustedImm(0x10000));
        consumeIndex(g, 1);
        advanceBy(g, patternIndex, 1);
        Jump_link(J, isBMPChar);
    }
    if (!group->duplicateNamedGroupId) {
        LINK_TO(branch32_crm(J, NotEqual, patternIndex, g->direction == Match_Backward ? subpatternStartAddress(g, group->subpatternId) : subpatternEndAddress(g, group->subpatternId)), loop);
        return;
    }
    GPRReg id = group->idRegister;
    if (g->decodeSurrogatePairs) {
        id = R(unicodeAndSubpatternIdTemp);
        load32_mr(J, duplicateNamedGroupAddress(g, group->duplicateNamedGroupId), id);
    }
    loadSubPatternAddress(g, id, character);
    LINK_TO(branch32_crm(J, NotEqual, patternIndex, (Address){ character, g->direction == Match_Backward ? 0 : 4 }), loop);
}
/// From start and end of the group: its size in `patternTemp`, and in `patternIndex` the place where the comparison begins.
static void computeBackReferenceSizeAndFirstPatternIndex(G *g, GPRReg patternIndex, GPRReg patternTemp)
{
    sub32_rr(J, patternIndex, patternTemp);
    if (g->direction == Match_Backward) add32_rr(J, patternTemp, patternIndex);
}
static void countReference(G *g, uint32_t frameLocation, GPRReg temporary)
{
    loadFromFrame(g, frameLocation + BackTrackInfo_matchAmount, temporary);
    add32_ir(J, TrustedImm(1), temporary);
    storeToFrame(g, temporary, frameLocation + BackTrackInfo_matchAmount);
}
static void generateBackReference(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const uint32_t base = term->frameLocation;
    const bool isOnce = term->quantityType == Quantifier_FixedCount && term->quantityMaxCount == 1;
    const GPRReg characterOrTemp = R(regT0), patternTemp = R(regT1), patternIndex = R(regT2);
    ReferredGroup group = { .subpatternId = term->backReferenceSubpatternId, .idRegister = g->decodeSurrogatePairs ? patternTemp : R(unicodeAndSubpatternIdTemp) };
    if (term->type == Term_NamedBackReference && g->pattern->numDuplicateNamedCaptureGroups) group.duplicateNamedGroupId = g->pattern->duplicateNamedGroupForSubpatternId[group.subpatternId];
    g->usesT2 = true;
    storeToFrame(g, R(index), base + BackTrackInfo_begin);
    if (!isOnce) storeNumberToFrame(g, 0, base + BackTrackInfo_matchAmount);
    JumpList matches = { 0 }, incompleteMatches = { 0 }, zeroLengthMatches = { 0 };
    if (term->quantityType == Quantifier_NonGreedy) {
        storeToFrame(g, R(index), base + BackTrackInfoBackReference_backReferenceSize);
        APPEND(&matches, MacroAssembler_jump(J));
        op->reentry = MacroAssembler_label(J);
    }
    if (group.duplicateNamedGroupId) {
        loadIdOfDuplicateName(g, &group);
        APPEND(&zeroLengthMatches, branchTest32_crr(J, Zero, group.idRegister, group.idRegister));
    }
    loadSubPattern(g, &group, patternIndex, patternTemp);
    APPEND(&zeroLengthMatches, branch32_cri(J, Equal, patternTemp, TrustedImm(-1)));
    if (isOnce || term->quantityType == Quantifier_NonGreedy) {
        Jump tryNonZeroMatch = branch32_crr(J, NotEqual, patternIndex, patternTemp);
        linkList(g, &zeroLengthMatches);
        storeNumberToFrame(g, 1, base + BackTrackInfo_matchAmount);
        APPEND(&matches, MacroAssembler_jump(J));
        Jump_link(J, tryNonZeroMatch);
    } else {
        APPEND(&zeroLengthMatches, branch32_crr(J, Equal, patternIndex, patternTemp));
        appendList(g, &matches, &zeroLengthMatches);
    }
    switch ((QuantifierType)term->quantityType) {
    case Quantifier_FixedCount: {
        Label outerLoop = MacroAssembler_label(J);
        computeBackReferenceSizeAndFirstPatternIndex(g, patternIndex, patternTemp);
        APPEND(&op->jumps, checkNotEnoughInput(g, patternTemp));
        matchBackreference(g, op, &group, &op->jumps, characterOrTemp, patternIndex, patternTemp);
        if (!isOnce) {
            countReference(g, base, characterOrTemp);
            APPEND(&matches, branch32_cri(J, Equal, characterOrTemp, ScriptImm((int32_t)term->quantityMaxCount)));
            loadSubPatternAgain(g, &group, patternIndex, patternTemp);
            LINK_TO(MacroAssembler_jump(J), outerLoop);
        }
        linkList(g, &matches);
        storeNumberToFrame(g, 1, base + BackTrackInfo_matchAmount);
        break;
    }
    case Quantifier_Greedy: {
        Label outerLoop = MacroAssembler_label(J);
        computeBackReferenceSizeAndFirstPatternIndex(g, patternIndex, patternTemp);
        storeToFrame(g, patternTemp, base + BackTrackInfoBackReference_backReferenceSize);
        APPEND(&matches, checkNotEnoughInput(g, patternTemp));
        matchBackreference(g, op, &group, &incompleteMatches, characterOrTemp, patternIndex, patternTemp);
        countReference(g, base, characterOrTemp);
        if (term->quantityMaxCount != quantifyInfinite) APPEND(&matches, branch32_cri(J, Equal, characterOrTemp, ScriptImm((int32_t)term->quantityMaxCount)));
        loadSubPatternAgain(g, &group, patternIndex, patternTemp);
        storeToFrame(g, R(index), base + BackTrackInfo_begin);
        LINK_TO(MacroAssembler_jump(J), outerLoop);
        linkList(g, &incompleteMatches);
        loadFromFrame(g, base + BackTrackInfo_begin, R(index));
        linkList(g, &matches);
        op->reentry = MacroAssembler_label(J);
        break;
    }
    case Quantifier_NonGreedy:
        storeToFrame(g, R(index), base + BackTrackInfo_begin);
        computeBackReferenceSizeAndFirstPatternIndex(g, patternIndex, patternTemp);
        APPEND(&matches, checkNotEnoughInput(g, patternTemp));
        matchBackreference(g, op, &group, &incompleteMatches, characterOrTemp, patternIndex, patternTemp);
        APPEND(&matches, MacroAssembler_jump(J));
        linkList(g, &incompleteMatches);
        loadFromFrame(g, base + BackTrackInfo_begin, R(index));
        linkList(g, &matches);
        break;
    }
}
static void backtrackBackReference(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const uint32_t base = term->frameLocation;
    const GPRReg matchAmount = R(regT0), temporary = R(regT1);
    JumpList failures = { 0 };
    linkList(g, &op->jumps);
    BacktrackingState_link(g);
    if (term->quantityType == Quantifier_FixedCount) {
        loadFromFrame(g, base + BackTrackInfo_begin, R(index));
        backtrackFallthrough(g);
        return;
    }
    emitStopCheck(g);
    if (term->quantityType == Quantifier_NonGreedy) APPEND(&failures, atEndOfInput(g));
    loadFromFrame(g, base + BackTrackInfo_matchAmount, matchAmount);
    if (term->quantityType == Quantifier_Greedy) {
        APPEND(&failures, branchTest32_crr(J, Zero, matchAmount, matchAmount));
        loadFromFrame(g, base + BackTrackInfoBackReference_backReferenceSize, temporary);
        rewindIndexByRegister(g, temporary);
        sub32_ir(J, TrustedImm(1), matchAmount);
    } else {
        if (term->quantityMaxCount != quantifyInfinite) APPEND(&failures, branch32_cri(J, AboveOrEqual, matchAmount, ScriptImm((int32_t)term->quantityMaxCount)));
        loadFromFrame(g, base + BackTrackInfo_begin, temporary);
        Jump indexAdvanced = branch32_crr(J, NotEqual, R(index), temporary);
        APPEND(&failures, branchTest32_crr(J, NonZero, matchAmount, matchAmount));
        Jump_link(J, indexAdvanced);
        add32_ir(J, TrustedImm(1), matchAmount);
    }
    storeToFrame(g, matchAmount, base + BackTrackInfo_matchAmount);
    LINK_TO(MacroAssembler_jump(J), op->reentry);
    linkList(g, &failures);
    if (term->quantityType == Quantifier_NonGreedy) loadFromFrame(g, base + BackTrackInfoBackReference_backReferenceSize, R(index));
    backtrackFallthrough(g);
}

static void readUnitAt(G *g, GPRReg position, GPRReg dest)
{
    BaseIndex address = { R(input), position, g->charSize == Char8 ? TimesOne : TimesTwo, 0, Extend_None };
    if (g->charSize == Char8) load8_xr(J, address, dest);
    else load16_xr(J, address, dest);
}
/// The search began at `matchPos`, and nothing in front of x is a line terminator: with `^` and `m` it has to be the beginning of a line. As in Bun, WebKit does not ask.
static void failInTheMiddleOfALine(G *g, YarrOp *op, JumpList *reachedInitialStart, GPRReg matchPos, const CharacterClass *newline)
{
    const GPRReg character = R(regT0), scratch = R(regT2);
    JumpList atLineStart = { 0 };
    APPEND(&atLineStart, MacroAssembler_jump(J));
    linkList(g, reachedInitialStart);
    APPEND(&atLineStart, branchTest32_crr(J, Zero, matchPos, matchPos));
    sub32_rir(J, matchPos, TrustedImm(1), character);
    readUnitAt(g, character, character);
    matchCharacterClass(g, character, scratch, (MatchTargets){ .succeeded = &atLineStart }, newline, true);
    APPEND(&op->jumps, MacroAssembler_jump(J));
    linkList(g, &atLineStart);
}
/// `.*x.*`: x has matched, and the match grows to both ends of its line, or with `s` to those of the text, but never in front of the place where the search began.
static void generateDotStarEnclosure(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const GPRReg character = R(regT0), matchPos = R(regT1), scratch = R(regT2), initialStart = R(regT3);
    const CharacterClass *newline = Yarr_sharedCharacterClass(SharedCharacterClass_newline);
    const bool isWholeText = !(term->currentFlags & YarrFlag_Multiline);
    JumpList foundBeginningNewLine = { 0 }, saveStartIndex = { 0 }, foundEndingNewLine = { 0 };
    const MatchTargets beginning = { .succeeded = &foundBeginningNewLine }, ending = { .succeeded = &foundEndingNewLine };
    g->usesT2 = true;
    if (term->currentFlags & YarrFlag_DotAll) {
        loadFromFrame(g, g->pattern->initialStartValueFrameLocation, matchPos);
        if (isWholeText && term->anchors.bolAnchor) APPEND(&op->jumps, branchTest32_crr(J, NonZero, matchPos, matchPos));
        setMatchStart(g, matchPos);
        move_rr(J, R(length), R(index));
        return;
    }
    getMatchStart(g, matchPos);
    loadFromFrame(g, g->pattern->initialStartValueFrameLocation, initialStart);
    APPEND(&saveStartIndex, branch32_crr(J, BelowOrEqual, matchPos, initialStart));
    Label findBOLLoop = MacroAssembler_label(J);
    sub32_ir(J, TrustedImm(1), matchPos);
    readUnitAt(g, matchPos, character);
    matchCharacterClass(g, character, scratch, beginning, newline, true);
    LINK_TO(branch32_crr(J, Above, matchPos, initialStart), findBOLLoop);
    APPEND(&saveStartIndex, MacroAssembler_jump(J));
    linkList(g, &foundBeginningNewLine);
    add32_ir(J, TrustedImm(1), matchPos);
    if (isWholeText || !term->anchors.bolAnchor) linkList(g, &saveStartIndex);
    else failInTheMiddleOfALine(g, op, &saveStartIndex, matchPos, newline);
    if (isWholeText && term->anchors.bolAnchor) APPEND(&op->jumps, branchTest32_crr(J, NonZero, matchPos, matchPos));
    setMatchStart(g, matchPos);
    move_rr(J, R(index), matchPos);
    Label findEOLLoop = MacroAssembler_label(J);
    APPEND(&foundEndingNewLine, branch32_crr(J, Equal, matchPos, R(length)));
    readUnitAt(g, matchPos, character);
    matchCharacterClass(g, character, scratch, ending, newline, true);
    add32_ir(J, TrustedImm(1), matchPos);
    LINK_TO(MacroAssembler_jump(J), findEOLLoop);
    linkList(g, &foundEndingNewLine);
    if (isWholeText && term->anchors.eolAnchor) APPEND(&op->jumps, branch32_crr(J, NotEqual, matchPos, R(length)));
    move_rr(J, matchPos, R(index));
}

/// ParenContext: what one round of a repeated group found when it began. It lies on the machine's stack, and one that is popped goes into a list and is taken again. Behind the fixed words come the
/// places of all groups, the words of names that several groups have, and the group's own part of the frame.
typedef struct ParenContext { struct ParenContext *next; uint32_t begin, matchAmount; uintptr_t returnAddress; } ParenContext;
static Address contextField(GPRReg context, size_t offset) { return (Address){ context, (int32_t)offset }; }
static Address contextSubpattern(GPRReg context, uint32_t subpattern) { return contextField(context, sizeof(ParenContext) + (size_t)(subpattern - 1) * 8); }
static Address contextDuplicateName(const G *g, GPRReg context, uint32_t group) { return contextField(context, sizeof(ParenContext) + (size_t)g->parenSubpatterns * 8 + (size_t)(group - 1) * 4); }
static uint32_t savedFrameOffset(const G *g) { return (uint32_t)sizeof(ParenContext) + g->parenSubpatterns * 8 + g->parenDuplicateNames * 4; }
static Address freeListAddress(const G *g) { return (Address){ R(matchingContext), offsetof(MatchingContextHolder, freeList) }; }
static void transfer64(G *g, Address from, Address to) { load64_mr(J, from, scratchRegister), store64_rm(J, scratchRegister, to), MacroAssembler_invalidateAllTempRegisters(J); }
static void transfer32(G *g, Address from, Address to) { load32_mr(J, from, scratchRegister), store32_rm(J, scratchRegister, to), MacroAssembler_invalidateAllTempRegisters(J); }

static void allocateParenContext(G *g, GPRReg result)
{
    APPEND(&g->hitMatchLimit, branchSub32_cir(J, Zero, TrustedImm(1), R(remainingMatchCount)));
    Jump allocateFromStack;
    if (R(freelistRegister) != InvalidReg) {
        allocateFromStack = branchTest64_crr(J, Zero, R(freelistRegister), R(freelistRegister));
        move_rr(J, R(freelistRegister), result);
        load64_mr(J, contextField(R(freelistRegister), offsetof(ParenContext, next)), R(freelistRegister));
    } else {
        load64_mr(J, freeListAddress(g), result);
        allocateFromStack = branchTest64_crr(J, Zero, result, result);
        transfer64(g, contextField(result, offsetof(ParenContext, next)), freeListAddress(g));
    }
    Jump done = MacroAssembler_jump(J);
    Jump_link(J, allocateFromStack);
    sub64_rir(J, stackPointerRegister, TrustedImm(roundUpToStackAlignment(savedFrameOffset(g) + g->parenFrameSlots * 8)), result);
    APPEND(&g->abortExecution, branch64_cmr(J, Above, (Address){ R(matchingContext), offsetof(MatchingContextHolder, stackLimit) }, result));
    move_rr(J, result, stackPointerRegister);
    Jump_link(J, done);
}
static void freeParenContext(G *g, GPRReg head)
{
    if (R(freelistRegister) != InvalidReg) {
        store64_rm(J, R(freelistRegister), contextField(head, offsetof(ParenContext, next)));
        move_rr(J, head, R(freelistRegister));
        return;
    }
    transfer64(g, freeListAddress(g), contextField(head, offsetof(ParenContext, next)));
    store64_rm(J, head, freeListAddress(g));
}
static void copySlots(G *g, bool isSave, Address frame, Address context, uint32_t slots)
{
    for (uint32_t i = 0; i < slots; i++) {
        Address frameSlot = offsetBy(frame, (int32_t)i * 8), contextSlot = offsetBy(context, (int32_t)i * 8);
        if (isSave) transfer64(g, frameSlot, contextSlot);
        else transfer64(g, contextSlot, frameSlot);
    }
}
#if !YARR_X64
static void copyWalking(G *g, bool isSave, GPRReg frame, GPRReg context, uint32_t slots)
{
    PostIndexAddress inFrame = { frame, (int32_t)slots * 8 }, inContext = { context, (int32_t)slots * 8 };
    if (slots == 2) transferPair64_qq(J, isSave ? inFrame : inContext, isSave ? inContext : inFrame);
    else transfer64_qq(J, isSave ? inFrame : inContext, isSave ? inContext : inFrame);
}
#endif
/// The words firstSlot to lastSlot of the frame, one by one if they are few, otherwise with two pointers that walk. `context` is the same afterwards, the other two registers are not.
static void emitFrameSlotsTransfer(G *g, bool isSave, GPRReg context, GPRReg framePointer, GPRReg scratch, uint32_t firstSlot, uint32_t lastSlot)
{
    enum { directCopySlotThreshold = YARR_X64 ? 16 : 5, slotsPerLoopIteration = 8, pairsPerLoopIteration = 4, minLoopIterations = 2 };
    if (firstSlot >= lastSlot) return;
    const uint32_t count = lastSlot - firstSlot;
    const Address frame = frameSlot(g, firstSlot);
    const int32_t saveArea = (int32_t)savedFrameOffset(g);
    if (count < directCopySlotThreshold) {
        copySlots(g, isSave, frame, (Address){ context, saveArea }, count);
        return;
    }
    add64_irr(J, TrustedImm(frame.offset), frame.base, framePointer);
    add64_ir(J, TrustedImm(saveArea), context);
    uint32_t walkedSlots = count;
#if YARR_X64
    uint32_t tailSlots = count % slotsPerLoopIteration;
    move_ir(J, TrustedImm(count / slotsPerLoopIteration), scratch);
    Label loopHead = MacroAssembler_label(J);
    copySlots(g, isSave, (Address){ framePointer, 0 }, (Address){ context, 0 }, slotsPerLoopIteration);
    add64_ir(J, TrustedImm(slotsPerLoopIteration * 8), framePointer);
    add64_ir(J, TrustedImm(slotsPerLoopIteration * 8), context);
    LINK_TO(branchSub32_cir(J, NonZero, TrustedImm(1), scratch), loopHead);
    copySlots(g, isSave, (Address){ framePointer, 0 }, (Address){ context, 0 }, tailSlots);
    walkedSlots -= tailSlots;
#else
    uint32_t tailPairs = count / 2;
    if (tailPairs >= pairsPerLoopIteration * minLoopIterations) {
        move_ir(J, TrustedImm(tailPairs / pairsPerLoopIteration), scratch);
        Label loopHead = MacroAssembler_label(J);
        for (int i = 0; i < pairsPerLoopIteration; i++) copyWalking(g, isSave, framePointer, context, 2);
        LINK_TO(branchSub32_cir(J, NonZero, TrustedImm(1), scratch), loopHead);
        tailPairs %= pairsPerLoopIteration;
    }
    for (uint32_t i = 0; i < tailPairs; i++) copyWalking(g, isSave, framePointer, context, 2);
    if (count & 1) copyWalking(g, isSave, framePointer, context, 1);
#endif
    sub64_ir(J, TrustedImm(saveArea + (int64_t)walkedSlots * 8), context);
}
/// The names that several groups have, of the groups inside of `term`, each once.
static void transferDuplicateNames(G *g, bool isSave, GPRReg context, const PatternTerm *term)
{
    if (!g->pattern->numDuplicateNamedCaptureGroups) return;
    const uint32_t *groupOf = g->pattern->duplicateNamedGroupForSubpatternId;
    for (uint32_t group = 1; group <= g->pattern->numDuplicateNamedCaptureGroups; group++) {
        bool isInside = false;
        for (uint32_t i = term->parentheses.subpatternId; i <= term->parentheses.lastSubpatternId; i++) isInside |= groupOf[i] == group;
        if (!isInside) continue;
        Address inOutput = duplicateNamedGroupAddress(g, group), inContext = contextDuplicateName(g, context, group);
        transfer32(g, isSave ? inOutput : inContext, isSave ? inContext : inOutput);
        if (isSave) store32_im(J, TrustedImm(0), inOutput);
    }
}
/// Afterwards `matchAmount` holds how many rounds there were before this one.
static void saveParenContext(G *g, GPRReg context, GPRReg matchAmount, GPRReg scratch, const PatternTerm *term)
{
    const uint32_t base = term->frameLocation;
    emitFrameSlotsTransfer(g, true, context, matchAmount, scratch, base + YarrStackSpaceForBackTrackInfoParentheses, term->parentheses.disjunction->callFrameSize);
    loadFromFrame(g, base + BackTrackInfoParentheses_matchAmount, matchAmount);
    storePair32_rrm(J, R(index), matchAmount, contextField(context, offsetof(ParenContext, begin)));
    if (term->parentheses.disjunction->alternatives.size > 1)
        transfer64(g, frameSlot(g, base + BackTrackInfoParentheses_returnAddress), contextField(context, offsetof(ParenContext, returnAddress)));
    if (!shouldRecordSubpatterns(g)) return;
    for (uint32_t i = term->parentheses.subpatternId; i <= term->parentheses.lastSubpatternId; i++) {
        transfer64(g, subpatternStartAddress(g, i), contextSubpattern(context, i));
        clearSubpattern(g, i);
    }
    transferDuplicateNames(g, true, context, term);
}
static void restoreParenContext(G *g, GPRReg context, GPRReg matchAmount, GPRReg scratch, const PatternTerm *term)
{
    const uint32_t base = term->frameLocation;
    emitFrameSlotsTransfer(g, false, context, matchAmount, scratch, base + YarrStackSpaceForBackTrackInfoParentheses, term->parentheses.disjunction->callFrameSize);
    loadPair32_mrr(J, contextField(context, offsetof(ParenContext, begin)), R(index), matchAmount);
    storeToFrame(g, R(index), base + BackTrackInfo_begin);
    storeToFrame(g, matchAmount, base + BackTrackInfoParentheses_matchAmount);
    if (term->parentheses.disjunction->alternatives.size > 1)
        transfer64(g, contextField(context, offsetof(ParenContext, returnAddress)), frameSlot(g, base + BackTrackInfoParentheses_returnAddress));
    if (!shouldRecordSubpatterns(g)) return;
    for (uint32_t i = term->parentheses.subpatternId; i <= term->parentheses.lastSubpatternId; i++) transfer64(g, contextSubpattern(context, i), subpatternStartAddress(g, i));
    transferDuplicateNames(g, false, context, term);
}

static Jump indexIsAtSlot(G *g, RelationalCondition cond, uint32_t frameLocation) { return branch32_crm(J, cond, R(index), frameSlot(g, frameLocation)); }
/// A round that took no letter: JavaScriptCore leaves it to the interpreter.
static void abortIfNothingWasTaken(G *g, const PatternTerm *term)
{
    if (!term->parentheses.disjunction->minimumSize) APPEND(&g->abortExecution, indexIsAtSlot(g, Equal, term->frameLocation + BackTrackInfo_begin));
}
static MatchTargets targetsOfString(G *g, YarrOp *op)
{
    if (op->alternative->isLastAlternative) return (MatchTargets){ .preferred = MatchSuccessFallThrough };
    return (MatchTargets){ &g->ops.data[op->endOp].jumps, &op->jumps, MatchFailFallThrough };
}
static void moveList(G *g, JumpList *to, JumpList *from) { appendList(g, to, from), clearList(from); }
static void generateNestedAlternativeBegin(G *g, YarrOp *op, MatchTargets *targets)
{
    if (op->op == Op_StringListAlternativeBegin) *targets = targetsOfString(g, op);
    if (op->op != Op_StringListAlternativeBegin || !op->term->parentheses.isEOLStringList) {
        if (op->checkAdjust) APPEND(&op->jumps, jumpIfNoAvailableInput(g, op->checkAdjust));
        return;
    }
    if (op->checkAdjust) consumeIndex(g, op->checkAdjust);
    APPEND(&g->stringListLengthMismatches, branch32_crr(J, NotEqual, R(index), R(length)));
    if (op->alternative->isLastAlternative) moveList(g, &op->jumps, &g->stringListLengthMismatches);
}
static void backtrackIfNothingWasTaken(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    if (term->quantityType == Quantifier_FixedCount || term->quantityMinCount || g->ops.data[op->previousOp].alternative->minimumSize) return;
    op->zeroLengthMatch = indexIsAtSlot(g, Equal, term->frameLocation + BackTrackInfo_begin);
}
/// The strings of such a list are sorted, the longest first, and only those that have exactly as many letters as are left can match.
static void generateNextEOLString(G *g, YarrOp *op, uint32_t lastCheckAdjust)
{
    if (lastCheckAdjust != op->checkAdjust) {
        uint32_t adjustOfLast = g->ops.data[g->ops.data[op->endOp].previousOp].checkAdjust;
        sub32_ir(J, TrustedImm((int32_t)(lastCheckAdjust - adjustOfLast)), R(index));
        APPEND(&g->stringListGroupFailures, MacroAssembler_jump(J));
        linkList(g, &g->stringListLengthMismatches);
        clearList(&g->stringListLengthMismatches);
        sub32_ir(J, TrustedImm((int32_t)(lastCheckAdjust - op->checkAdjust)), R(index));
        APPEND(&g->stringListLengthMismatches, branch32_crr(J, NotEqual, R(index), R(length)));
    }
    if (!op->alternative->isLastAlternative) return;
    moveList(g, &op->jumps, &g->stringListLengthMismatches);
    moveList(g, &op->jumps, &g->stringListGroupFailures);
}
static void generateNestedAlternativeNext(G *g, YarrOp *op, MatchTargets *targets)
{
    YarrOp *endOp = &g->ops.data[op->endOp], *prevOp = &g->ops.data[op->previousOp];
    const bool isString = op->op == Op_StringListAlternativeNext;
    if (isString) *targets = targetsOfString(g, op);
    if (op->op == Op_NestedAlternativeNext) op->returnAddress = storeToFrameWithPatch(g, op->term->frameLocation + BackTrackInfoParentheses_returnAddress);
    backtrackIfNothingWasTaken(g, op);
    if (!isString) APPEND(&endOp->jumps, MacroAssembler_jump(J));
    op->reentry = MacroAssembler_label(J);
    if (!isString) {
        if (op->checkAdjust) APPEND(&op->jumps, jumpIfNoAvailableInput(g, op->checkAdjust));
        return;
    }
    linkList(g, &prevOp->jumps);
    clearList(&prevOp->jumps);
    if (op->term->parentheses.isEOLStringList) {
        generateNextEOLString(g, op, prevOp->checkAdjust);
        return;
    }
    addToIndex(g, (int64_t)op->checkAdjust - prevOp->checkAdjust);
    APPEND(&op->jumps, jumpIfNoAvailableInput(g, 0));
}
static void generateNestedAlternativeEnd(G *g, YarrOp *op)
{
    if (op->op == Op_NestedAlternativeEnd) op->returnAddress = storeToFrameWithPatch(g, op->term->frameLocation + BackTrackInfoParentheses_returnAddress);
    backtrackIfNothingWasTaken(g, op);
    linkList(g, &op->jumps);
    clearList(&op->jumps);
}
static void generateParenthesesOnceBegin(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    if (term->quantityType == Quantifier_NonGreedy) {
        storeNumberToFrame(g, -1, term->frameLocation + BackTrackInfo_begin);
        APPEND(&op->jumps, MacroAssembler_jump(J));
        op->reentry = MacroAssembler_label(J);
    }
    if (term->quantityType != Quantifier_FixedCount) storeToFrame(g, R(index), term->frameLocation + BackTrackInfo_begin);
    if (recordsCapture(g, term)) emitCaptureStart(g, term, op->checkedOffset, R(regT0), term->quantityType == Quantifier_FixedCount ? term->parentheses.disjunction->minimumSize : 0);
}
static void generateParenthesesOnceEnd(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    if (term->quantityType != Quantifier_FixedCount) abortIfNothingWasTaken(g, term);
    if (recordsCapture(g, term)) emitCaptureEnd(g, term, op->checkedOffset, R(regT0));
    if (term->quantityType == Quantifier_Greedy) op->reentry = MacroAssembler_label(J);
    else if (term->quantityType == Quantifier_NonGreedy) linkList(g, &g->ops.data[op->previousOp].jumps);
}
/// Nothing stands behind a terminal group, so it never gives a round back. With a minimum of one the place where it began says whether a round has matched: each round takes a letter.
static void generateParenthesesTerminalBegin(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    if (term->quantityMinCount) storeToFrame(g, R(index), term->frameLocation + BackTrackInfoParenthesesTerminal_entryPosition);
    op->reentry = MacroAssembler_label(J);
    storeToFrame(g, R(index), term->frameLocation + BackTrackInfo_begin);
}
static void generateParenthesesTerminalEnd(G *g, YarrOp *op)
{
    abortIfNothingWasTaken(g, op->term);
    LINK_TO(MacroAssembler_jump(J), g->ops.data[op->previousOp].reentry);
    op->reentry = MacroAssembler_label(J);
}
/// N rounds of a content that has nothing to try again. The word of the return address keeps the place where the group began.
static void generateParenthesesFixedCountBegin(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const uint32_t base = term->frameLocation;
    storeToFrame(g, R(index), base + BackTrackInfoParentheses_returnAddress);
    storeNumberToFrame(g, 0, base + BackTrackInfoParentheses_matchAmount);
    op->reentry = MacroAssembler_label(J);
    if (shouldRecordSubpatterns(g))
        for (uint32_t i = term->parentheses.subpatternId + (term->capture ? 1 : 0); i <= term->parentheses.lastSubpatternId; i++) clearSubpattern(g, i);
    if (recordsCapture(g, term)) emitCaptureStart(g, term, op->checkedOffset, R(regT0), 0);
    storeToFrame(g, R(index), base + BackTrackInfo_begin);
}
static void generateParenthesesFixedCountEnd(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const uint32_t matchAmount = term->frameLocation + BackTrackInfoParentheses_matchAmount;
    abortIfNothingWasTaken(g, term);
    if (recordsCapture(g, term)) emitCaptureEnd(g, term, op->checkedOffset, R(regT0));
    loadFromFrame(g, matchAmount, R(regT0));
    add32_ir(J, TrustedImm(1), R(regT0));
    storeToFrame(g, R(regT0), matchAmount);
    LINK_TO(branch32_cri(J, Below, R(regT0), ScriptImm((int32_t)term->quantityMaxCount)), g->ops.data[op->previousOp].reentry);
    op->reentry = MacroAssembler_label(J);
}
/// The general group. Each round pushes a ParenContext with the state before it, and matchAmount counts those on the stack. A fixed count is the case where minimum and maximum are equal.
static void generateParenthesesBegin(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const uint32_t base = term->frameLocation;
    const GPRReg current = R(regT0), new = R(regT1), count = R(regT2);
    storeNumberToFrame(g, 0, base + BackTrackInfoParentheses_matchAmount);
    storeNumberToFrame(g, 0, base + BackTrackInfoParentheses_parenContextHead);
    if (term->quantityType == Quantifier_NonGreedy && !term->quantityMinCount) {
        storeNumberToFrame(g, -1, base + BackTrackInfo_begin);
        APPEND(&op->jumps, MacroAssembler_jump(J));
    }
    op->reentry = MacroAssembler_label(J);
    emitStopCheck(g);
    loadFromFrame(g, base + BackTrackInfoParentheses_parenContextHead, current);
    allocateParenContext(g, new);
    store64_rm(J, current, contextField(new, offsetof(ParenContext, next)));
    storeToFrame(g, new, base + BackTrackInfoParentheses_parenContextHead);
    saveParenContext(g, new, count, R(regT3), term);
    add32_ir(J, TrustedImm(1), count);
    storeToFrame(g, count, base + BackTrackInfoParentheses_matchAmount);
    storeToFrame(g, R(index), base + BackTrackInfo_begin);
    if (recordsCapture(g, term)) emitCaptureStart(g, term, op->checkedOffset, R(regT0), 0);
}
static void generateParenthesesEnd(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    YarrOp *beginOp = &g->ops.data[op->previousOp];
    const GPRReg count = R(regT1);
    abortIfNothingWasTaken(g, term);
    loadFromFrame(g, term->frameLocation + BackTrackInfoParentheses_matchAmount, count);
    if (recordsCapture(g, term)) emitCaptureEnd(g, term, op->checkedOffset, R(regT0));
    switch ((QuantifierType)term->quantityType) {
    case Quantifier_FixedCount:
    case Quantifier_Greedy:
        LINK_TO(term->quantityMaxCount == quantifyInfinite ? MacroAssembler_jump(J) : branch32_cri(J, Below, count, ScriptImm((int32_t)term->quantityMaxCount)), beginOp->reentry);
        break;
    case Quantifier_NonGreedy:
        if (term->quantityMinCount) LINK_TO(branch32_cri(J, Below, count, ScriptImm((int32_t)term->quantityMinCount)), beginOp->reentry);
        linkList(g, &beginOp->jumps);
        break;
    }
    op->reentry = MacroAssembler_label(J);
}
static void generateParentheticalAssertionBegin(G *g, YarrOp *op)
{
    storeToFrame(g, R(index), op->term->frameLocation + BackTrackInfo_begin);
    if (op->checkAdjust) rewindIndex(g, op->checkAdjust);
}
static void generateParentheticalAssertionEnd(G *g, YarrOp *op)
{
    loadFromFrame(g, op->term->frameLocation + BackTrackInfo_begin, R(index));
    if (!op->term->invert) return;
    emitClearCapturesForTerm(g, op->term);
    APPEND(&op->jumps, MacroAssembler_jump(J));
    op->reentry = MacroAssembler_label(J);
}

static bool nothingToBacktrack(const G *g) { const BacktrackingState *s = &g->backtrackingState; return !s->laterFailures.size && !s->pendingReturns.size && !s->pendingFallthrough; }
static void backtrackZeroLengthMatch(G *g, const YarrOp *op) { if (Jump_isSet(op->zeroLengthMatch)) backtrackTo(g, op->zeroLengthMatch); }
static void backtrackReturnAddress(G *g, const YarrOp *op) { Vector_append(g->arena, &g->backtrackingState.pendingReturns, op->returnAddress); }
/// Out of an alternative: to the next one, or after the last back out of the group. The jump of the last goes over the list of the End to the Begin.
static void backtrackNestedAlternative(G *g, YarrOp *op)
{
    YarrOp *nextOp = &g->ops.data[op->nextOp], *endOp = &g->ops.data[op->endOp];
    const bool isBegin = op->previousOp == notFound, isLastAlternative = nextOp->nextOp == notFound;
    backtrackToList(g, &op->jumps);
    if (!op->checkAdjust) {
        if (!isLastAlternative) BacktrackingState_linkTo(g, nextOp->reentry);
        else if (!isBegin) BacktrackingState_takeBacktracksToJumpList(g, &nextOp->jumps);
    } else if (!nothingToBacktrack(g)) {
        BacktrackingState_link(g);
        rewindIndex(g, op->checkAdjust);
        if (!isLastAlternative) LINK_TO(MacroAssembler_jump(J), nextOp->reentry);
        else if (!isBegin) APPEND(&nextOp->jumps, MacroAssembler_jump(J));
        else backtrackFallthrough(g);
    }
    backtrackZeroLengthMatch(g, op);
    if (op->op == Op_NestedAlternativeNext) backtrackReturnAddress(g, op);
    if (isBegin) backtrackToList(g, &endOp->jumps);
    op->contentBacktrackEntryLabel = MacroAssembler_label(J);
}
static void backtrackNestedAlternativeEnd(G *g, YarrOp *op)
{
    backtrackZeroLengthMatch(g, op);
    if (op->op == Op_NestedAlternativeEnd) {
        BacktrackingState_link(g);
        loadFromFrameAndJump(g, op->term->frameLocation + BackTrackInfoParentheses_returnAddress);
        backtrackReturnAddress(g, op);
    }
    op->contentBacktrackEntryLabel = MacroAssembler_label(J);
}
static void backtrackParenthesesOnceBegin(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const bool isGreedy = term->quantityType == Quantifier_Greedy;
    if (!recordsCapture(g, term) && !isGreedy) return;
    BacktrackingState_link(g);
    if (shouldRecordSubpatterns(g)) {
        uint32_t first = term->parentheses.subpatternId, last = isGreedy ? term->parentheses.lastSubpatternId : first;
        for (uint32_t i = first; i <= last; i++) {
            clearSubpattern(g, i);
            storeDuplicateNamedGroupSubpatternId(g, i, 0);
        }
    }
    if (isGreedy) {
        storeNumberToFrame(g, -1, term->frameLocation + BackTrackInfo_begin);
        LINK_TO(MacroAssembler_jump(J), g->ops.data[op->nextOp].reentry);
        linkList(g, &op->jumps);
    }
    backtrackFallthrough(g);
}
static Jump hadSkippedGroup(G *g, const PatternTerm *term) { return branch32_cmi(J, Equal, frameSlot(g, term->frameLocation + BackTrackInfo_begin), TrustedImm(-1)); }
static void backtrackParenthesesOnceEnd(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    YarrOp *beginOp = &g->ops.data[op->previousOp];
    if (term->quantityType != Quantifier_FixedCount) {
        BacktrackingState_link(g);
        Jump hadSkipped = hadSkippedGroup(g, term);
        if (term->quantityType == Quantifier_Greedy) APPEND(&beginOp->jumps, hadSkipped);
        else LINK_TO(hadSkipped, beginOp->reentry);
        backtrackFallthrough(g);
    }
    backtrackToList(g, &op->jumps);
}
static void backtrackParenthesesTerminalBegin(G *g, YarrOp *op)
{
    YarrOp *endOp = &g->ops.data[op->nextOp];
    if (!op->term->quantityMinCount) {
        BacktrackingState_linkTo(g, endOp->reentry);
        return;
    }
    BacktrackingState_link(g);
    LINK_TO(indexIsAtSlot(g, NotEqual, op->term->frameLocation + BackTrackInfoParenthesesTerminal_entryPosition), endOp->reentry);
    backtrackFallthrough(g);
}
static void backtrackParenthesesFixedCountBegin(G *g, YarrOp *op)
{
    BacktrackingState_link(g);
    loadFromFrame(g, op->term->frameLocation + BackTrackInfoParentheses_returnAddress, R(index));
    emitClearCapturesForTerm(g, op->term);
    backtrackFallthrough(g);
}
/// The last round is given back: its context brings the state before it. Then either the rounds that are left are enough, or the content of the round before is tried again.
static void backtrackParenthesesBegin(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    const uint32_t base = term->frameLocation;
    const GPRReg current = R(regT0), new = R(regT1), count = R(regT2);
    YarrOp *endOp = &g->ops.data[op->nextOp];
    BacktrackingState_link(g);
    loadFromFrame(g, base + BackTrackInfoParentheses_parenContextHead, current);
    restoreParenContext(g, current, count, R(regT3), term);
    load64_mr(J, contextField(current, offsetof(ParenContext, next)), new);
    freeParenContext(g, current);
    storeToFrame(g, new, base + BackTrackInfoParentheses_parenContextHead);
    Jump noPreviousIteration = branchTest32_crr(J, Zero, count, count);
    load32_mr(J, contextField(new, offsetof(ParenContext, begin)), R(regT3));
    storeToFrame(g, R(regT3), base + BackTrackInfo_begin);
    if (term->quantityType == Quantifier_NonGreedy) {
        LINK_TO(MacroAssembler_jump(J), endOp->contentBacktrackEntryLabel);
        Jump_link(J, noPreviousIteration);
        if (!term->parentheses.isCopy) emitClearCapturesForTerm(g, term);
    } else if (term->quantityMinCount) {
        LINK_TO(branch32_cri(J, AboveOrEqual, count, ScriptImm((int32_t)term->quantityMinCount)), endOp->reentry);
        LINK_TO(MacroAssembler_jump(J), endOp->contentBacktrackEntryLabel);
        Jump_link(J, noPreviousIteration);
        linkList(g, &op->jumps);
        emitClearCapturesForTerm(g, term);
    } else {
        LINK_TO(MacroAssembler_jump(J), endOp->reentry);
        Jump_link(J, noPreviousIteration);
        storeNumberToFrame(g, -1, base + BackTrackInfo_begin);
        LINK_TO(MacroAssembler_jump(J), endOp->reentry);
        linkList(g, &op->jumps);
    }
    storeNumberToFrame(g, -1, base + BackTrackInfo_begin);
    backtrackFallthrough(g);
}
static void backtrackParenthesesEnd(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    YarrOp *beginOp = &g->ops.data[op->previousOp];
    BacktrackingState_link(g);
    if (term->quantityType == Quantifier_Greedy) APPEND(&beginOp->jumps, hadSkippedGroup(g, term));
    else if (term->quantityType == Quantifier_NonGreedy) {
        const GPRReg begin = R(regT0), count = R(regT1);
        JumpList exceededMatchLimit = { 0 };
        loadFromFrame(g, term->frameLocation + BackTrackInfo_begin, begin);
        LINK_TO(branch32_cri(J, Equal, begin, TrustedImm(-1)), beginOp->reentry);
        if (term->quantityMaxCount != quantifyInfinite) {
            loadFromFrame(g, term->frameLocation + BackTrackInfoParentheses_matchAmount, count);
            APPEND(&exceededMatchLimit, branch32_cri(J, AboveOrEqual, count, ScriptImm((int32_t)term->quantityMaxCount)));
        }
        LINK_TO(branch32_crr(J, g->direction == Match_Backward ? Below : Above, R(index), begin), beginOp->reentry);
        linkList(g, &exceededMatchLimit);
    }
    backtrackFallthrough(g);
    backtrackToList(g, &op->jumps);
    op->contentBacktrackEntryLabel = MacroAssembler_label(J);
}
static void backtrackParentheticalAssertionBegin(G *g, YarrOp *op)
{
    YarrOp *endOp = &g->ops.data[op->nextOp];
    if (op->checkAdjust || op->term->invert) {
        BacktrackingState_link(g);
        if (op->checkAdjust) consumeIndex(g, op->checkAdjust);
        if (op->term->invert) {
            emitClearCapturesForTerm(g, op->term);
            LINK_TO(MacroAssembler_jump(J), endOp->reentry);
        } else backtrackFallthrough(g);
    }
    backtrackToList(g, &endOp->jumps);
}
/// Nobody goes back into an assertion.
static void backtrackParentheticalAssertionEnd(G *g, YarrOp *op)
{
    const PatternTerm *term = op->term;
    if (!term->invert && shouldRecordSubpatterns(g) && term->parentheses.lastSubpatternId >= term->parentheses.subpatternId) {
        BacktrackingState_link(g);
        emitClearCapturesForTerm(g, term);
        backtrackFallthrough(g);
    }
    BacktrackingState_takeBacktracksToJumpList(g, &op->jumps);
    APPEND(&op->jumps, MacroAssembler_jump(J));
}

static void generateTerm(G *g, uint32_t opIndex, const MatchTargets *targets)
{
    const PatternTerm *term = g->ops.data[opIndex].term;
    switch ((PatternTermType)term->type) {
    case Term_PatternCharacter:
        switch ((QuantifierType)term->quantityType) {
        case Quantifier_FixedCount:
            if (term->quantityMaxCount == 1) generatePatternCharacterOnce(g, opIndex, targets);
            else generatePatternCharacterFixed(g, opIndex);
            break;
        case Quantifier_Greedy: generatePatternCharacterGreedy(g, opIndex); break;
        case Quantifier_NonGreedy: generatePatternCharacterNonGreedy(g, opIndex); break;
        }
        break;
    case Term_CharacterClass:
        switch ((QuantifierType)term->quantityType) {
        case Quantifier_FixedCount:
            if (term->quantityMaxCount == 1) generateCharacterClassOnce(g, opIndex);
            else generateCharacterClassFixed(g, opIndex);
            break;
        case Quantifier_Greedy: generateCharacterClassGreedy(g, opIndex); break;
        case Quantifier_NonGreedy: generateCharacterClassNonGreedy(g, opIndex); break;
        }
        break;
    case Term_AssertionBOL: generateAssertionBOL(g, &g->ops.data[opIndex]); break;
    case Term_AssertionEOL: generateAssertionEOL(g, &g->ops.data[opIndex]); break;
    case Term_AssertionBOI: generateAssertionBOI(g, &g->ops.data[opIndex]); break;
    case Term_AssertionEOI: generateAssertionEOI(g, &g->ops.data[opIndex]); break;
    case Term_AssertionWordBoundary: generateAssertionWordBoundary(g, &g->ops.data[opIndex]); break;
    case Term_NumberedBackReference: case Term_NamedBackReference: generateBackReference(g, &g->ops.data[opIndex]); break;
    case Term_DotStarEnclosure: generateDotStarEnclosure(g, &g->ops.data[opIndex]); break;
    case Term_NumberedForwardReference:
    case Term_NamedForwardReference:
        break;
    case Term_ParenthesesSubpattern:
    case Term_ParentheticalAssertion:
        abort();
    }
}
static void backtrackTerm(G *g, uint32_t opIndex)
{
    const PatternTerm *term = g->ops.data[opIndex].term;
    switch ((PatternTermType)term->type) {
    case Term_PatternCharacter:
        switch ((QuantifierType)term->quantityType) {
        case Quantifier_FixedCount: backtrackTermDefault(g, opIndex); break;
        case Quantifier_Greedy: backtrackPatternCharacterGreedy(g, opIndex); break;
        case Quantifier_NonGreedy: backtrackPatternCharacterNonGreedy(g, opIndex); break;
        }
        break;
    case Term_CharacterClass:
        switch ((QuantifierType)term->quantityType) {
        case Quantifier_FixedCount:
            if (term->quantityMaxCount == 1) backtrackCharacterClassOnce(g, opIndex);
            else backtrackCharacterClassFixed(g, opIndex);
            break;
        case Quantifier_Greedy: backtrackCharacterClassGreedy(g, opIndex); break;
        case Quantifier_NonGreedy: backtrackCharacterClassNonGreedy(g, opIndex); break;
        }
        break;
    case Term_AssertionBOL: case Term_AssertionEOL: case Term_AssertionBOI: case Term_AssertionEOI: case Term_AssertionWordBoundary: case Term_DotStarEnclosure: backtrackTermDefault(g, opIndex); break;
    case Term_NumberedBackReference: case Term_NamedBackReference: backtrackBackReference(g, &g->ops.data[opIndex]); break;
    case Term_NumberedForwardReference:
    case Term_NamedForwardReference:
        break;
    case Term_ParenthesesSubpattern:
    case Term_ParentheticalAssertion:
        abort();
    }
}
/// The match begins `minimumSize` letters in front of the index.
static void setMatchStartBefore(G *g, uint32_t minimumSize)
{
    if (!minimumSize) {
        setMatchStart(g, R(index));
        return;
    }
    sub32_rir(J, R(index), TrustedImm((int32_t)minimumSize), R(regT0));
    setMatchStart(g, R(regT0));
}
/// With `u` or `v` no match begins in the middle of a pair. Only a body that can match without a letter needs the question: any other reads errorCodePoint there. The match that failed began `size` letters
/// in front of the index; if the letter behind that is the second half of a pair, the index goes one further.
static bool skipsMiddleOfPair(const G *g) { return g->decodeSurrogatePairs && !g->pattern->body->minimumSize; }
static void skipMiddleOfPair(G *g, uint32_t size)
{
    if (!skipsMiddleOfPair(g)) return;
    JumpList isWhole = { 0 };
    add32_irr(J, TrustedImm(1 - (int32_t)size), R(index), R(regT0));
    APPEND(&isWhole, branch32_crr(J, AboveOrEqual, R(regT0), R(length)));
    load32_xr(J, (BaseIndex){ R(input), R(regT0), TimesTwo, -2, Extend_None }, R(regT0));
    and32_ir(J, TrustedImm(surrogateTagMask), R(regT0));
    APPEND(&isWhole, branch32_cri(J, NotEqual, R(regT0), TrustedImm(surrogatePairTags)));
    add32_ir(J, TrustedImm(1), R(index));
    linkList(g, &isWhole);
}
void YarrGenerator_readCharacterRaw(G *g, uint32_t offset, GPRReg result) { readCharacterRawFrom(g, offset, result, R(index)); }
void YarrGenerator_readCharacter(G *g, uint32_t offset, GPRReg result) { readCharacter(g, offset, result); }
void YarrGenerator_matchCharacterClass(G *g, GPRReg character, GPRReg scratch, JumpList *matched, const CharacterClass *c) { matchCharacterClass(g, character, scratch, (MatchTargets){ .succeeded = matched }, c, false); }
const uint8_t *YarrGenerator_addLatin1Table(G *g, const uint8_t *table) { return addLatin1Table(g, table); }
uint64_t *YarrGenerator_boyerMooreBitmap(G *g, const uint64_t map[2])
{
    YarrBoyerMooreData *data = g->boyerMooreData;
    Vector_for(&data->maps, i) if (!memcmp(data->maps.data[i], map, 16)) return data->maps.data[i];
    appendNative(g, &data->maps, copyNative(g, map, 16));
    return Vector_last(&data->maps);
}
void YarrGenerator_setMatchStartBefore(G *g, uint32_t minimumSize) { setMatchStartBefore(g, minimumSize); }
void YarrGenerator_emitStopCheck(G *g) { emitStopCheck(g); }
bool YarrGenerator_mayCall(const G *g) { return mayCall(g); }
uint32_t Yarr_sharedLeadSurrogate(const CharacterClass *c) { return sharedLeadSurrogate(c); }
static void generateBodyAlternativeBegin(G *g, YarrOp *op)
{
    if (g->useFirstNonBMPCharacterOptimization) move_ir(J, TrustedImm(0), R(firstCharacterAdditionalReadSize));
    APPEND(&op->jumps, jumpIfNoAvailableInput(g, op->alternative->minimumSize));
    op->reentry = MacroAssembler_label(J);
    bool checkedSharedLead = YarrSearch_emitPrefilters(g, op);
    initAdvanceLatch(g, op->alternative->minimumSize);
    if (op->bodyAltDispatchInfo) YarrSearch_emitDispatch(g, (uint32_t)(op - g->ops.data), checkedSharedLead);
}
static void generateBodyAlternativeEnd(G *g, YarrOp *op)
{
    const PatternAlternative *prior = g->ops.data[op->previousOp].alternative, *alternative = op->alternative;
    if (g->pattern->body->hasFixedSize) {
        if (prior->minimumSize) sub32_rir(J, R(index), TrustedImm((int32_t)prior->minimumSize), R(returnRegister));
        else move_rr(J, R(index), R(returnRegister));
        if (shouldRecordSubpatterns(g)) storePair32_rrm(J, R(returnRegister), R(index), subpatternStartAddress(g, 0));
    } else {
        getMatchStart(g, R(returnRegister));
        if (shouldRecordSubpatterns(g)) store32_rm(J, R(index), subpatternEndAddress(g, 0));
    }
    move_rr(J, R(index), R(returnRegister2));
    generateReturn(g);
    if (op->op == Op_BodyAlternativeNext) {
        op->reentry = MacroAssembler_label(J);
        if (op->bodyAltDispatchInfo) YarrSearch_linkEntries(g, op);
        if (shouldRecordSubpatterns(g) && prior->lastSubpatternId)
            for (uint32_t i = prior->firstSubpatternId ? prior->firstSubpatternId : 1; i <= prior->lastSubpatternId; i++) clearSubpattern(g, i);
        addToIndex(g, (int64_t)alternative->minimumSize - prior->minimumSize);
        if (alternative->minimumSize > prior->minimumSize) APPEND(&op->jumps, jumpIfNoAvailableInput(g, 0));
    } else if (op->nextOp == notFound) {
        op->reentry = MacroAssembler_label(J);
        addToIndex(g, -(int64_t)prior->minimumSize);
    }
}
static void backtrackBodyAlternative(G *g, YarrOp *op)
{
    YarrOp *ops = g->ops.data, *endOp = &ops[op->nextOp], *beginOp = &ops[op->beginOp];
    const PatternAlternative *alternative = op->alternative;
    const PatternDisjunction *body = g->pattern->body;
    const uint32_t size = alternative->minimumSize, beginSize = beginOp->alternative->minimumSize;
    const bool isSticky = g->pattern->flags & YarrFlag_Sticky, onceThrough = endOp->nextOp == notFound;
    if (endOp->op != Op_BodyAlternativeEnd) {
        uint32_t retryOp = op->bodyAltDispatchInfo ? YarrSearch_retryOp(op) : op->nextOp;
        BacktrackingState_linkTo(g, retryOp == notFound ? YarrSearch_advanceLabel(beginOp) : ops[retryOp].reentry);
        return;
    }
    JumpList lastStickyAlternativeFailures = { 0 };
    if (onceThrough) BacktrackingState_linkTo(g, endOp->reentry);
    else if (isSticky) BacktrackingState_takeBacktracksToJumpList(g, &lastStickyAlternativeFailures);
    else if (body->hasFixedSize && size > beginSize && size - beginSize == 1 && !g->useFirstNonBMPCharacterOptimization && !skipsMiddleOfPair(g)) BacktrackingState_linkTo(g, beginOp->reentry);
    else {
        BacktrackingState_link(g);
        if (beginOp->bodyAltDispatchInfo) YarrSearch_linkAdvance(g, beginOp);
        skipMiddleOfPair(g, size);
        if (!body->hasFixedSize) {
            GPRReg start = R(regT0);
            if (size == 1 && !g->useFirstNonBMPCharacterOptimization) start = R(index);
            else if (size) sub32_rir(J, R(index), TrustedImm((int32_t)size - 1), R(regT0));
            else add32_irr(J, TrustedImm(1), R(index), R(regT0));
            if (g->useFirstNonBMPCharacterOptimization) add32_rr(J, R(firstCharacterAdditionalReadSize), R(regT0));
            setMatchStart(g, start);
        }
        if (g->useFirstNonBMPCharacterOptimization) add32_rr(J, R(firstCharacterAdditionalReadSize), R(index));
        addToIndex(g, (int64_t)beginSize - size + 1);
        LINK_TO(size > beginSize && !g->useFirstNonBMPCharacterOptimization && !skipsMiddleOfPair(g) ? MacroAssembler_jump(J) : checkInput(g), beginOp->reentry);
    }
    Label firstInputCheckFailed = MacroAssembler_label(J);
    YarrOp *prevOp = beginOp, *nextOp = &ops[beginOp->nextOp];
    while (nextOp->op != Op_BodyAlternativeEnd) {
        linkList(g, &prevOp->jumps);
        int64_t delta = (int64_t)nextOp->alternative->minimumSize - prevOp->alternative->minimumSize;
        addToIndex(g, delta);
        if (delta < 0) {
            Jump fail = jumpIfNoAvailableInput(g, 0);
            initAdvanceLatch(g, nextOp->alternative->minimumSize);
            addToIndex(g, -delta);
            LINK_TO(MacroAssembler_jump(J), nextOp->reentry);
            Jump_link(J, fail);
        }
        prevOp = nextOp;
        nextOp = &ops[nextOp->nextOp];
    }
    if (onceThrough) {
        JumpList_linkTo(J, &op->jumps, endOp->reentry);
        LINK_TO(MacroAssembler_jump(J), endOp->reentry);
        return;
    }
    linkList(g, &op->jumps);
    if (!isSticky) skipMiddleOfPair(g, size);
    bool needsToUpdateMatchStart = !body->hasFixedSize;
    if (needsToUpdateMatchStart && size == 1) {
        setMatchStart(g, R(index));
        needsToUpdateMatchStart = false;
    }
    if (!isSticky) {
        if (size == body->minimumSize && g->useFirstNonBMPCharacterOptimization) add32_rr(J, R(firstCharacterAdditionalReadSize), R(index));
        addToIndex(g, (int64_t)body->minimumSize - size + 1);
        Jump matchFailed = jumpIfNoAvailableInput(g, 0);
        if (needsToUpdateMatchStart) setMatchStartBefore(g, body->minimumSize);
        if (beginSize == body->minimumSize) LINK_TO(MacroAssembler_jump(J), beginOp->reentry);
        else {
            addToIndex(g, (int64_t)beginSize - body->minimumSize);
            LINK_TO(checkInput(g), beginOp->reentry);
            LINK_TO(MacroAssembler_jump(J), firstInputCheckFailed);
        }
        Jump_link(J, matchFailed);
    }
    linkList(g, &lastStickyAlternativeFailures);
    generateFailReturn(g);
}
static void YarrGenerator_generate(G *g)
{
    Vector(MatchTargets) termMatchTargets = { 0 };
    Vector_append(g->arena, &termMatchTargets, (MatchTargets){ 0 });
    for (uint32_t opIndex = 0; opIndex < g->ops.size; opIndex++) {
        YarrOp *op = &g->ops.data[opIndex];
        g->direction = op->direction;
        switch ((YarrOpCode)op->op) {
        case Op_Term: generateTerm(g, opIndex, &Vector_last(&termMatchTargets)); break;
        case Op_SimpleNestedAlternativeBegin: case Op_StringListAlternativeBegin: case Op_NestedAlternativeBegin: generateNestedAlternativeBegin(g, op, &Vector_last(&termMatchTargets)); break;
        case Op_SimpleNestedAlternativeNext: case Op_StringListAlternativeNext: case Op_NestedAlternativeNext: generateNestedAlternativeNext(g, op, &Vector_last(&termMatchTargets)); break;
        case Op_SimpleNestedAlternativeEnd: case Op_StringListAlternativeEnd: case Op_NestedAlternativeEnd: generateNestedAlternativeEnd(g, op); break;
        case Op_ParenthesesSubpatternOnceBegin: Vector_append(g->arena, &termMatchTargets, (MatchTargets){ 0 }), generateParenthesesOnceBegin(g, op); break;
        case Op_ParenthesesSubpatternOnceEnd: termMatchTargets.size--, generateParenthesesOnceEnd(g, op); break;
        case Op_ParenthesesSubpatternTerminalBegin: Vector_append(g->arena, &termMatchTargets, (MatchTargets){ 0 }), generateParenthesesTerminalBegin(g, op); break;
        case Op_ParenthesesSubpatternTerminalEnd: termMatchTargets.size--, generateParenthesesTerminalEnd(g, op); break;
        case Op_ParenthesesSubpatternFixedCountBegin: Vector_append(g->arena, &termMatchTargets, (MatchTargets){ 0 }), generateParenthesesFixedCountBegin(g, op); break;
        case Op_ParenthesesSubpatternFixedCountEnd: termMatchTargets.size--, generateParenthesesFixedCountEnd(g, op); break;
        case Op_ParenthesesSubpatternBegin: Vector_append(g->arena, &termMatchTargets, (MatchTargets){ 0 }), generateParenthesesBegin(g, op); break;
        case Op_ParenthesesSubpatternEnd: termMatchTargets.size--, generateParenthesesEnd(g, op); break;
        case Op_ParentheticalAssertionBegin: Vector_append(g->arena, &termMatchTargets, (MatchTargets){ 0 }), generateParentheticalAssertionBegin(g, op); break;
        case Op_ParentheticalAssertionEnd: termMatchTargets.size--, generateParentheticalAssertionEnd(g, op); break;
        case Op_BodyAlternativeBegin: generateBodyAlternativeBegin(g, op); break;
        case Op_BodyAlternativeNext: case Op_BodyAlternativeEnd: generateBodyAlternativeEnd(g, op); break;
        case Op_MatchFailed: generateFailReturn(g); break;
        }
    }
}
static void YarrGenerator_backtrack(G *g)
{
    for (uint32_t opIndex = g->ops.size; opIndex--;) {
        YarrOp *op = &g->ops.data[opIndex];
        g->direction = op->direction;
        switch ((YarrOpCode)op->op) {
        case Op_Term: backtrackTerm(g, opIndex); break;
        case Op_SimpleNestedAlternativeBegin: case Op_StringListAlternativeBegin: case Op_NestedAlternativeBegin:
        case Op_SimpleNestedAlternativeNext: case Op_StringListAlternativeNext: case Op_NestedAlternativeNext: backtrackNestedAlternative(g, op); break;
        case Op_SimpleNestedAlternativeEnd: case Op_StringListAlternativeEnd: case Op_NestedAlternativeEnd: backtrackNestedAlternativeEnd(g, op); break;
        case Op_ParenthesesSubpatternOnceBegin: backtrackParenthesesOnceBegin(g, op); break;
        case Op_ParenthesesSubpatternOnceEnd: backtrackParenthesesOnceEnd(g, op); break;
        case Op_ParenthesesSubpatternTerminalBegin: backtrackParenthesesTerminalBegin(g, op); break;
        case Op_ParenthesesSubpatternTerminalEnd: case Op_ParenthesesSubpatternFixedCountEnd: backtrackToList(g, &op->jumps); break;
        case Op_ParenthesesSubpatternFixedCountBegin: backtrackParenthesesFixedCountBegin(g, op); break;
        case Op_ParenthesesSubpatternBegin: backtrackParenthesesBegin(g, op); break;
        case Op_ParenthesesSubpatternEnd: backtrackParenthesesEnd(g, op); break;
        case Op_ParentheticalAssertionBegin: backtrackParentheticalAssertionBegin(g, op); break;
        case Op_ParentheticalAssertionEnd: backtrackParentheticalAssertionEnd(g, op); break;
        case Op_BodyAlternativeBegin: case Op_BodyAlternativeNext: backtrackBodyAlternative(g, op); break;
        case Op_BodyAlternativeEnd: case Op_MatchFailed: break;
        }
    }
}

static uint32_t appendOp(G *g, YarrOpCode op, uint32_t checkedOffset)
{
    Vector_append(g->arena, &g->ops, (YarrOp){ .op = op, .index = g->ops.size, .direction = g->direction, .checkedOffset = checkedOffset, .previousOp = notFound, .nextOp = notFound, .beginOp = notFound,
        .endOp = notFound });
    return g->ops.size - 1;
}
static void recordAlternativeEndOp(G *g, uint32_t endIndex)
{
    for (uint32_t i = endIndex; i != notFound; i = g->ops.data[i].previousOp) g->ops.data[i].endOp = endIndex;
}
/// Fixed letters before a class of one letter each: the cheaper comparison first.
static void optimizeAlternative(const G *g, PatternAlternative *alternative)
{
    for (uint32_t i = 0; i + 1 < alternative->terms.size; i++) {
        PatternTerm *term = &alternative->terms.data[i], *nextTerm = term + 1, copy = *term;
        if (term->type != Term_CharacterClass || term->quantityType != Quantifier_FixedCount || term->invert || nextTerm->type != Term_PatternCharacter || nextTerm->quantityType != Quantifier_FixedCount)
            continue;
        if ((g->decodeSurrogatePairs || CharacterClass_hasNonBMPCharacters(term->characterClass)) && !CharacterClass_hasOneCharacterSize(term->characterClass)) continue;
        *term = *nextTerm;
        *nextTerm = copy;
    }
}
static bool isSafeToRecurse(const G *g) { return (const char *)__builtin_frame_address(0) > (const char *)g->compilerStackLimit; }
static void opCompileAlternative(G *g, uint32_t checkedOffset, PatternAlternative *alternative);
/// `adjustLess`: letters of the alternatives that the caller has checked already.
static void opCompileNestedAlternatives(G *g, uint32_t checkedOffset, PatternTerm *term, YarrOpCode begin, YarrOpCode next, YarrOpCode end, uint32_t adjustLess)
{
    PatternDisjunction *disjunction = term->parentheses.disjunction;
    uint32_t beginOp = appendOp(g, begin, 0), last = beginOp;
    g->ops.data[beginOp].beginOp = beginOp;
    g->ops.data[beginOp].term = term;
    Vector_for(&disjunction->alternatives, i) {
        PatternAlternative *alternative = disjunction->alternatives.data[i];
        uint32_t checkAdjust = alternative->minimumSize - adjustLess, offset;
        if (__builtin_add_overflow(checkedOffset, checkAdjust, &offset)) {
            g->failureReason = YarrJIT_OffsetTooLarge;
            return;
        }
        g->ops.data[last].checkAdjust = checkAdjust;
        g->ops.data[last].checkedOffset = offset;
        opCompileAlternative(g, offset, alternative);
        uint32_t this = appendOp(g, next, 0);
        g->ops.data[last].alternative = alternative;
        g->ops.data[last].nextOp = this;
        g->ops.data[this].previousOp = last;
        g->ops.data[this].beginOp = beginOp;
        g->ops.data[this].term = term;
        last = this;
    }
    g->ops.data[last].op = end;
    g->ops.data[last].checkedOffset = checkedOffset;
    recordAlternativeEndOp(g, last);
}
static void joinBeginAndEnd(G *g, uint32_t begin, uint32_t end, PatternTerm *term)
{
    g->ops.data[begin].term = g->ops.data[end].term = term;
    g->ops.data[begin].nextOp = end;
    g->ops.data[end].previousOp = begin;
}
static bool disjunctionContainsBacktrackableContent(const PatternDisjunction *disjunction)
{
    if (disjunction->alternatives.size > 1) return true;
    Vector_for(&disjunction->alternatives, i) {
        const PatternAlternative *alternative = disjunction->alternatives.data[i];
        Vector_for(&alternative->terms, k) {
            const PatternTerm *term = &alternative->terms.data[k];
            if (term->quantityType != Quantifier_FixedCount || term->type == Term_NumberedBackReference || term->type == Term_NamedBackReference) return true;
            if ((term->type == Term_ParenthesesSubpattern || term->type == Term_ParentheticalAssertion) && disjunctionContainsBacktrackableContent(term->parentheses.disjunction)) return true;
        }
    }
    return false;
}
static int longerFirst(const void *a, const void *b)
{
    uint32_t left = (*(PatternAlternative *const *)a)->minimumSize, right = (*(PatternAlternative *const *)b)->minimumSize;
    return (left < right) - (left > right);
}
static void opCompileParenthesesSubpattern(G *g, uint32_t checkedOffset, PatternTerm *term)
{
    if (!isSafeToRecurse(g)) {
        g->failureReason = YarrJIT_ParenthesisNestedTooDeep;
        return;
    }
    PatternDisjunction *disjunction = term->parentheses.disjunction;
    const bool isFixed = term->quantityType == Quantifier_FixedCount;
    bool isStringList = false, isSimple = disjunction->alternatives.size == 1;
    YarrOpCode begin, end;
    if (term->quantityMaxCount == 1 && !term->parentheses.isCopy) {
        begin = Op_ParenthesesSubpatternOnceBegin, end = Op_ParenthesesSubpatternOnceEnd;
        isStringList = term->parentheses.isStringList;
        if (isStringList && term->parentheses.isEOLStringList) {
            Vector_last(&disjunction->alternatives)->isLastAlternative = false;
            qsort(disjunction->alternatives.data, disjunction->alternatives.size, sizeof(PatternAlternative *), longerFirst);
            Vector_last(&disjunction->alternatives)->isLastAlternative = true;
        }
    } else if (term->parentheses.isTerminal) {
        begin = Op_ParenthesesSubpatternTerminalBegin, end = Op_ParenthesesSubpatternTerminalEnd;
        isSimple = true;
    } else if (isFixed && isSimple && !(term->quantityMaxCount > 1 && disjunctionContainsBacktrackableContent(disjunction)))
        begin = Op_ParenthesesSubpatternFixedCountBegin, end = Op_ParenthesesSubpatternFixedCountEnd;
    else {
        begin = Op_ParenthesesSubpatternBegin, end = Op_ParenthesesSubpatternEnd;
        g->containsNestedSubpatterns = true;
        g->usesT2 |= isFixed;
    }
    uint32_t parenBegin = appendOp(g, begin, checkedOffset);
    opCompileNestedAlternatives(g, checkedOffset, term, isStringList ? Op_StringListAlternativeBegin : isSimple ? Op_SimpleNestedAlternativeBegin : Op_NestedAlternativeBegin,
        isStringList ? Op_StringListAlternativeNext : isSimple ? Op_SimpleNestedAlternativeNext : Op_NestedAlternativeNext,
        isStringList ? Op_StringListAlternativeEnd : isSimple ? Op_SimpleNestedAlternativeEnd : Op_NestedAlternativeEnd, isFixed && term->quantityMaxCount == 1 ? disjunction->minimumSize : 0);
    joinBeginAndEnd(g, parenBegin, appendOp(g, end, checkedOffset), term);
}
static void opCompileParentheticalAssertion(G *g, uint32_t checkedOffset, PatternTerm *term)
{
    if (!isSafeToRecurse(g)) {
        g->failureReason = YarrJIT_ParenthesisNestedTooDeep;
        return;
    }
    const uint8_t previousDirection = g->direction;
    const bool isBackward = term->matchDirection == Match_Backward || previousDirection == Match_Backward;
    uint32_t parenBegin = appendOp(g, Op_ParentheticalAssertionBegin, term->inputPosition);
    g->ops.data[parenBegin].checkAdjust = checkedOffset - term->inputPosition;
    g->direction = term->matchDirection;
    opCompileNestedAlternatives(g, isBackward ? 0 : term->inputPosition, term, Op_SimpleNestedAlternativeBegin, Op_SimpleNestedAlternativeNext, Op_SimpleNestedAlternativeEnd, 0);
    g->direction = previousDirection;
    joinBeginAndEnd(g, parenBegin, appendOp(g, Op_ParentheticalAssertionEnd, checkedOffset), term);
}
static void opCompileAlternative(G *g, uint32_t checkedOffset, PatternAlternative *alternative)
{
    optimizeAlternative(g, alternative);
    Vector_for(&alternative->terms, i) {
        PatternTerm *term = &alternative->terms.data[i];
        if (term->type == Term_ParenthesesSubpattern) {
            opCompileParenthesesSubpattern(g, checkedOffset, term);
            continue;
        }
        if (term->type == Term_ParentheticalAssertion) {
            opCompileParentheticalAssertion(g, checkedOffset, term);
            continue;
        }
        appendOp(g, Op_Term, checkedOffset);
        Vector_last(&g->ops).term = term;
    }
}
/// Alternatives of the body from `*current` on, as long as they are `onceThrough` or not. Gives the first operation.
static uint32_t opCompileBodyAlternatives(G *g, PatternDisjunction *disjunction, uint32_t *current, bool onceThrough)
{
    uint32_t beginOp = appendOp(g, Op_BodyAlternativeBegin, 0), last = beginOp;
    g->ops.data[beginOp].beginOp = beginOp;
    const uint32_t first = *current;
    if (!onceThrough) YarrSearch_collect(g, disjunction, first, beginOp);
    while (*current < disjunction->alternatives.size && disjunction->alternatives.data[*current]->onceThrough == onceThrough) {
        PatternAlternative *alternative = disjunction->alternatives.data[(*current)++];
        g->ops.data[last].checkedOffset = alternative->minimumSize;
        opCompileAlternative(g, alternative->minimumSize, alternative);
        uint32_t this = appendOp(g, Op_BodyAlternativeNext, 0);
        g->ops.data[last].alternative = alternative;
        g->ops.data[last].nextOp = this;
        g->ops.data[this].previousOp = last;
        g->ops.data[this].beginOp = beginOp;
        last = this;
    }
    g->ops.data[last].op = Op_BodyAlternativeEnd;
    g->ops.data[last].nextOp = onceThrough ? notFound : beginOp;
    recordAlternativeEndOp(g, last);
    if (!onceThrough) YarrSearch_setUpDispatch(g, disjunction, first, beginOp);
    return beginOp;
}
static void opCompileBody(G *g, PatternDisjunction *disjunction)
{
    if (!isSafeToRecurse(g)) {
        g->failureReason = YarrJIT_ParenthesisNestedTooDeep;
        return;
    }
    uint32_t current = 0;
    if (disjunction->alternatives.size && disjunction->alternatives.data[0]->onceThrough) opCompileBodyAlternatives(g, disjunction, &current, true);
    if (current == disjunction->alternatives.size) appendOp(g, Op_MatchFailed, 0);
    else opCompileBodyAlternatives(g, disjunction, &current, false);
}

static uint32_t alignCallFrameSizeInBytes(uint32_t words) { return roundUpToStackAlignment(words * 8); }
static void YarrGenerator_init(G *g, MacroAssembler *jit, VM *vm, YarrPattern *pattern, YarrCharSize size, YarrExecutionMode mode)
{
    bool eitherUnicode = pattern->flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets), ignoreCase = pattern->flags & YarrFlag_IgnoreCase;
    bool records = mode == IncludeSubpatterns || (mode == MatchOnly && pattern->containsBackreferences);
    *g = (G){ .jit = jit, .arena = MacroAssembler_arena(jit), .vm = vm, .pattern = pattern, .charSize = size, .executionMode = mode, .regs = YARR_JIT_DEFAULT_REGISTERS,
        .decodeSurrogatePairs = size == Char16 && eitherUnicode, .unicodeIgnoreCase = eitherUnicode && ignoreCase,
        .decode16BitForBackreferencesWithCalls = size == Char16 && pattern->containsBackreferences && (ignoreCase || pattern->containsModifiers),
        .callFrameSizeInBytes = alignCallFrameSizeInBytes(pattern->body->callFrameSize), .parenSubpatterns = records ? pattern->numSubpatterns : 0,
        .parenDuplicateNames = records ? pattern->numDuplicateNamedCaptureGroups : 0, .parenFrameSlots = pattern->maxParenContextFrameSize };
    if (mode == MatchOnly && pattern->containsBackreferences) {
        g->needsInternalSubpatternOutput = true;
        g->internalSubpatternOutputOffsetInFrame = pattern->body->callFrameSize;
        g->callFrameSizeInBytes = alignCallFrameSizeInBytes(pattern->body->callFrameSize + (pattern->numSubpatterns + 1) * 2 + pattern->numDuplicateNamedCaptureGroups);
    }
}
static void skipToEndAnchoredStart(G *g)
{
    uint32_t size = g->pattern->endAnchoredFixedSize;
    if (size == endAnchoredFixedSizeNotSet) return;
    JumpList noStartAdjustment = { 0 };
    APPEND(&noStartAdjustment, branch32_cri(J, Below, R(length), TrustedImm((int32_t)size)));
    sub32_rir(J, R(length), TrustedImm((int32_t)size), R(regT0));
    APPEND(&noStartAdjustment, branch32_crr(J, AboveOrEqual, R(index), R(regT0)));
    move_rr(J, R(regT0), R(index));
    linkList(g, &noStartAdjustment);
}
static void addBacktrackTask(G *g)
{
    BacktrackTask task = { g->backtrackingState.backtrackRecords.data, g->backtrackingState.backtrackRecords.size };
    if (task.size) MacroAssembler_addLinkTask(J, linkBacktrackRecords, &task, sizeof task);
}
static void beginMatch(G *g)
{
    if (!g->pattern->body->hasFixedSize) setMatchStart(g, R(index));
    if (g->pattern->saveInitialStartValue) storeToFrame(g, R(index), g->pattern->initialStartValueFrameLocation);
}
static void YarrGenerator_compile(G *g, YarrCodeBlock *codeBlock)
{
    const YarrPattern *pattern = g->pattern;
    g->useFirstNonBMPCharacterOptimization = !YARR_X64 && g->decodeSurrogatePairs && !(pattern->flags & YarrFlag_Multiline) && !pattern->containsBOL && !pattern->containsLookbehinds
        && !pattern->containsModifiers && pattern->body->minimumSize;
    opCompileBody(g, g->pattern->body);
    if (g->failureReason) {
        codeBlock->failureReason = g->failureReason;
        return;
    }
    calleeSaveRegisters(g);
    generateEnter(g);
    Label startOfMainCode = MacroAssembler_label(J);
    Jump hasInput = checkInput(g);
    generateFailReturn(g);
    Jump_link(J, hasInput);
    skipToEndAnchoredStart(g);
    if (g->callFrameSizeInBytes) {
        sub64_rir(J, stackPointerRegister, TrustedImm(g->callFrameSizeInBytes), R(regT0));
        APPEND(&g->abortExecution, branch64_cmr(J, Above, (Address){ argumentGPR4, offsetof(MatchingContextHolder, stackLimit) }, R(regT0)));
        move_rr(J, R(regT0), stackPointerRegister);
    }
    if (g->decodeSurrogatePairs) getEffectiveAddress_xr(J, (BaseIndex){ R(input), R(length), TimesTwo, 0, Extend_None }, R(endOfStringAddress));
    if (g->containsNestedSubpatterns) {
        if (R(matchingContext) != argumentGPR4) move_rr(J, argumentGPR4, R(matchingContext));
        move_ir(J, TrustedImm(YarrMatchLimit), R(remainingMatchCount));
        if (R(freelistRegister) != InvalidReg) move_ir(J, TrustedImm(0), R(freelistRegister));
        else store64_im(J, TrustedImm(0), (Address){ R(matchingContext), offsetof(MatchingContextHolder, freeList) });
    }
    const uint32_t checksOfFrame = g->abortExecution.size;
    emitClearAllCaptures(g);
    beginMatch(g);
    YarrGenerator_generate(g);
    YarrGenerator_backtrack(g);
    codeBlock->searchKind = g->searchKind;
    uint32_t codeSize = MacroAssembler_label(J).offset - startOfMainCode.offset;
    bool canInline = g->executionMode != IncludeSubpatterns && !(pattern->flags & (YarrFlag_Global | YarrFlag_Sticky)) && !mayCall(g) && !g->containsNestedSubpatterns && !pattern->containsBackreferences
        && !pattern->saveInitialStartValue && g->abortExecution.size == checksOfFrame && !g->usesSIMD;
    generateJITFailReturn(g);
    addBacktrackTask(g);
    if (g->slowReads.size) {
        generateSlowRead(g);
        addRoutineTask(g, g->slowReads.data, g->slowReads.size, g->slowRead);
    }
    if (g->equivalenceCalls.size) {
        generateAreCanonicallyEquivalent(g);
        addRoutineTask(g, g->equivalenceCalls.data, g->equivalenceCalls.size, g->areCanonicallyEquivalent);
    }
    LinkBuffer *l = LinkBuffer_new(J, g->vm, Profile_YarrJIT, JITCompilationCanFail);
    ExecutableMemoryHandle *handle = l ? LinkBuffer_finalizeCode(l, "Yarr") : NULL;
    if (!handle) {
        codeBlock->failureReason = YarrJIT_ExecutableMemoryAllocationFailure;
        return;
    }
    if (g->executionMode == IncludeSubpatterns) codeBlock->code[g->charSize] = handle;
    else {
        codeBlock->matchOnly[g->charSize] = handle;
        YarrInlineStats *stats = &codeBlock->matchOnlyStats[g->charSize];
        stats->codeSize = codeSize;
        stats->stackSize = g->callFrameSizeInBytes;
        stats->needsTemp2 = g->usesT2;
        atomic_store_explicit(&stats->canInline, canInline, memory_order_release);
    }
}
static void failInline(MacroAssembler *jit, const YarrJITRegisters *registers)
{
    move_ir(jit, TrustedImm((int64_t)JSRegExpJITCodeFailure), registers->returnRegister);
    move_ir(jit, TrustedImm(0), registers->returnRegister2);
}
/// The code ends behind its last instruction, whatever the answer. The frame lies at the machine's stack pointer, `reservedFrameSize` bytes that the caller keeps free.
static void YarrGenerator_compileInline(G *g, uint32_t reservedFrameSize)
{
    opCompileBody(g, g->pattern->body);
    if (g->pattern->containsBackreferences || g->containsNestedSubpatterns || g->callFrameSizeInBytes > reservedFrameSize) abort();
    if (g->failureReason) {
        failInline(J, &g->regs);
        return;
    }
    if (g->usesT2 && R(regT2) == InvalidReg) abort();
    Jump hasInput = checkInput(g);
    generateFailReturn(g);
    Jump_link(J, hasInput);
    skipToEndAnchoredStart(g);
    if (g->decodeSurrogatePairs) getEffectiveAddress_xr(J, (BaseIndex){ R(input), R(length), TimesTwo, 0, Extend_None }, R(endOfStringAddress));
    emitClearAllCaptures(g);
    beginMatch(g);
    YarrGenerator_generate(g);
    YarrGenerator_backtrack(g);
    if (g->abortExecution.size || g->hitMatchLimit.size || g->slowReads.size || g->equivalenceCalls.size) abort();
    generateJITFailReturn(g);
    linkList(g, &g->inlinedFailedMatch);
    linkList(g, &g->inlinedMatched);
    addBacktrackTask(g);
}
void Yarr_jitCompileInlinedTest(MacroAssembler *jit, VM *vm, const void *stackLimit, JSString *pattern, uint8_t flags, YarrCharSize size, YarrBoyerMooreData *data, const YarrJITRegisters *registers, uint32_t reservedFrameSize)
{
    if (pattern->fiber & isRopeInPointer) {
        failInline(jit, registers);
        return;
    }
    const StringImpl *text = (const StringImpl *)pattern->fiber;
    Arena arena;
    YarrPattern tree;
    Arena_begin(&arena);
    YarrErrorCode error = YarrPattern_new(NULL, &tree, &arena, text->data, text->length, text->hashAndFlags & StringImpl_flagIs8Bit ? Char8 : Char16, flags, InlineTest, stackLimit);
    if (error != YarrError_NoError || tree.containsUnsignedLengthPattern) failInline(jit, registers);
    else {
        G g;
        YarrGenerator_init(&g, jit, vm, &tree, size, InlineTest);
        g.regs = *registers;
        g.boyerMooreData = data;
        g.compilerStackLimit = stackLimit;
        YarrGenerator_compileInline(&g, reservedFrameSize);
    }
    YarrPattern_end(NULL, &tree);
    Arena_end(&arena);
}

static void freeTables(VM *vm, YarrBoyerMooreData *data)
{
    Vector_for(&data->maps, i) Yarr_freeNative(vm, data->maps.data[i]);
    Vector_for(&data->latin1Tables, i) Yarr_freeNative(vm, data->latin1Tables.data[i]);
    Yarr_freeNative(vm, data->maps.data);
    Yarr_freeNative(vm, data->latin1Tables.data);
}
void YarrBoyerMooreData_free(YarrBoyerMooreData *data)
{
    if (data) freeTables(NULL, data);
    free(data);
}
/// Gives back the four codes and the tables that they read. The block itself belongs to whoever made it, and is empty afterwards.
void YarrCodeBlock_clear(VM *vm, YarrCodeBlock *codeBlock)
{
    for (int i = 0; i < 2; i++) {
        if (codeBlock->code[i]) ExecutableMemoryHandle_deref(vm, codeBlock->code[i]);
        if (codeBlock->matchOnly[i]) ExecutableMemoryHandle_deref(vm, codeBlock->matchOnly[i]);
    }
    freeTables(vm, &codeBlock->boyerMooreData);
    Vector_for(&codeBlock->characterClassBitTables, i) Yarr_freeNative(vm, codeBlock->characterClassBitTables.data[i]);
    Yarr_freeNative(vm, codeBlock->characterClassBitTables.data);
    *codeBlock = (YarrCodeBlock){ .regExp = codeBlock->regExp };
}
void Yarr_jitCompile(VM *vm, YarrPattern *pattern, YarrCharSize size, const void *sample, uint32_t sampleLength, YarrCodeBlock *out, YarrExecutionMode mode)
{
    if (pattern->containsUnsignedLengthPattern) {
        out->failureReason = YarrJIT_OffsetTooLarge;
        return;
    }
    G g;
    YarrGenerator_init(&g, MacroAssembler_new(pattern->arena), vm, pattern, size, mode);
    g.codeBlock = out;
    g.sample = sample, g.sampleLength = sampleLength;
    g.boyerMooreData = &out->boyerMooreData;
    g.compilerStackLimit = VM_fields(vm)->softStackLimit;
    YarrGenerator_compile(&g, out);
}
