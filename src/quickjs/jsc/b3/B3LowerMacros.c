/// JavaScriptCore: b3/B3LowerMacros.cpp, runtime/MathCommon.h (powerOfTwoDivisorForDoubleMod) (BSD, two clauses). Opcodes that no processor has become several that it has, written anew in
/// C. Without the opcodes of WebAssembly GC.
#include <math.h>
#include "B3Lowering.h"

typedef struct SwitchCase { int64_t value; B3FrequentedBlock target; } SwitchCase;

typedef struct MacroLowering {
    B3Procedure *proc;
    B3BlockInsertionSet blockInsertionSet;
    B3InsertionSet insertionSet;
    B3UseCounts useCounts;
    B3BasicBlock *block;
    uint32_t index;
    B3Value *value;
    B3Origin origin;
    bool changed;
} MacroLowering;

static B3Value *insert(MacroLowering *m, B3Kind kind, B3Value *a, B3Value *b) { return B3InsertionSet_insertNew(&m->insertionSet, m->index, kind, m->origin, a, b, NULL); }
static B3Value *insert1(MacroLowering *m, B3Opcode o, B3Value *a) { return insert(m, B3Kind_make(o), a, NULL); }
static B3Value *insert2(MacroLowering *m, B3Opcode o, B3Value *a, B3Value *b) { return insert(m, B3Kind_make(o), a, b); }
static B3Value *insertValue(MacroLowering *m, B3Value *v) { return B3InsertionSet_insertValue(&m->insertionSet, m->index, v); }
static B3Value *insertDouble(MacroLowering *m, double d) { return insertValue(m, B3Procedure_addDoubleConstant(m->proc, m->origin, d)); }
static B3Value *append(MacroLowering *m, B3BasicBlock *block, B3Opcode o, B3Value *a, B3Value *b) { return B3BasicBlock_appendNew(m->proc, block, B3Kind_make(o), m->origin, a, b, NULL); }
static B3Value *appendInt(MacroLowering *m, B3BasicBlock *block, B3Type type, int64_t value) { return B3BasicBlock_appendIntConstant(m->proc, block, m->origin, type, value); }
static B3Value *appendUpsilon(MacroLowering *m, B3BasicBlock *block, B3Value *v) { return B3BasicBlock_appendValue(m->proc, block, B3Procedure_addUpsilon(m->proc, m->origin, v, NULL)); }
static B3BasicBlock *newBlock(MacroLowering *m) { return B3BlockInsertionSet_newBefore(&m->blockInsertionSet, m->block); }
static B3BasicBlock *split(MacroLowering *m)
{
    return B3BlockInsertionSet_splitForward(&m->blockInsertionSet, m->block, &m->index, &m->insertionSet, __builtin_nan(""));
}

static void replaceWith(MacroLowering *m, B3Value *v)
{
    B3Value_replaceWithIdentity(m->value, v);
    m->changed = true;
}

static void appendJumpTo(MacroLowering *m, B3BasicBlock *block, B3BasicBlock *target)
{
    B3BasicBlock_setSuccessor(block, B3FrequentedBlock_normal(target));
    append(m, block, B3_Jump, NULL, NULL);
}

/// The Phi of all Upsilons takes the place of the value.
static void replaceWithPhiOf(MacroLowering *m, B3BasicBlock *before, uint32_t count, B3Value *const *upsilons)
{
    B3Value *phi = insertValue(m, B3Procedure_add(m->proc, B3Kind_make(B3_Phi), m->value->type, m->origin, 0, NULL));
    for (uint32_t i = 0; i < count; i++)
        ((B3UpsilonValue *)upsilons[i])->phi = phi;
    replaceWith(m, phi);
    B3BasicBlock_updatePredecessorsAfter(before);
}

/// den + 1 is 0 or 1, unsigned, only for the two denominators that the instruction does not like.
static void makeDivisionChill(MacroLowering *m, B3Opcode nonChillOpcode)
{
    if (B3_isARM64)
        return;
    B3Value *num = m->value->child[0], *den = m->value->child[1];
    B3Type type = m->value->type;
    B3Value *one = B3InsertionSet_insertIntConstant(&m->insertionSet, m->index, m->origin, type, 1);
    B3Value *isDenOK = insert2(m, B3_Above, insert2(m, B3_Add, den, one), one);
    B3BasicBlock *before = split(m), *normalDivCase = newBlock(m), *shadyDenCase = newBlock(m), *zeroDenCase = newBlock(m), *neg1DenCase = newBlock(m), *intMinCase = newBlock(m);

    B3BasicBlock_replaceLastWithNew(m->proc, before, B3Kind_make(B3_Branch), m->origin, isDenOK);
    B3BasicBlock_setSuccessors(before, B3FrequentedBlock_normal(normalDivCase), B3FrequentedBlock_rare(shadyDenCase));

    B3Value *normalResult = appendUpsilon(m, normalDivCase, append(m, normalDivCase, nonChillOpcode, num, den));
    appendJumpTo(m, normalDivCase, m->block);

    B3BasicBlock_setSuccessors(shadyDenCase, B3FrequentedBlock_normal(neg1DenCase), B3FrequentedBlock_rare(zeroDenCase));
    append(m, shadyDenCase, B3_Branch, den, NULL);

    B3Value *zeroResult = appendUpsilon(m, zeroDenCase, appendInt(m, zeroDenCase, type, 0));
    appendJumpTo(m, zeroDenCase, m->block);

    B3Value *badNumerator = appendInt(m, neg1DenCase, type, type == B3_Int32 ? INT32_MIN : INT64_MIN);
    append(m, neg1DenCase, B3_Branch, append(m, neg1DenCase, B3_Equal, num, badNumerator), NULL);
    B3BasicBlock_setSuccessors(neg1DenCase, B3FrequentedBlock_rare(intMinCase), B3FrequentedBlock_normal(normalDivCase));

    B3Value *intMinResult = appendUpsilon(m, intMinCase, nonChillOpcode == B3_Div ? badNumerator : appendInt(m, intMinCase, type, 0));
    appendJumpTo(m, intMinCase, m->block);
    replaceWithPhiOf(m, before, 3, (B3Value *const[]){ normalResult, zeroResult, intMinResult });
}

/// arm64: the division of the processor gives 0 for a denominator of 0, so only the remainder needs a branch.
static void lowerChillModOnARM64(MacroLowering *m)
{
    B3Value *num = m->value->child[0], *den = m->value->child[1];
    B3BasicBlock *before = split(m), *zeroDenCase = newBlock(m), *normalModCase = newBlock(m);
    B3BasicBlock_replaceLastWithNew(m->proc, before, B3Kind_make(B3_Branch), m->origin, den);
    B3BasicBlock_setSuccessors(before, B3FrequentedBlock_normal(normalModCase), B3FrequentedBlock_rare(zeroDenCase));

    B3Value *quotient = B3BasicBlock_appendNew(m->proc, normalModCase, B3Kind_chill(B3_Div), m->origin, num, den, NULL);
    B3Value *result = append(m, normalModCase, B3_Sub, num, append(m, normalModCase, B3_Mul, quotient, den));
    B3Value *normalResult = appendUpsilon(m, normalModCase, result);
    appendJumpTo(m, normalModCase, m->block);

    B3Value *zeroResult = appendUpsilon(m, zeroDenCase, appendInt(m, zeroDenCase, m->value->type, 0));
    appendJumpTo(m, zeroDenCase, m->block);
    replaceWithPhiOf(m, before, 2, (B3Value *const[]){ normalResult, zeroResult });
}

static void subtractQuotient(MacroLowering *m, B3Kind division)
{
    B3Value *num = m->value->child[0], *den = m->value->child[1];
    B3Value *multipliedBack = insert2(m, B3_Mul, insert(m, division, num, den), den);
    replaceWith(m, insert2(m, B3_Sub, num, multipliedBack));
}

/// 0 when there is none: |constant| when it is a power of two and no smaller than 1, because then x - trunc(x / |constant|) * |constant| is exact.
static double powerOfTwoDivisorForDoubleMod(double constant)
{
    double divisor = fabs(constant);
    int exponent;
    return isfinite(divisor) && divisor >= 1 && frexp(divisor, &exponent) == 0.5 ? divisor : 0;
}

static bool lowerDoubleModByPowerOfTwo(MacroLowering *m)
{
    B3Value *left = m->value->child[0], *right = m->value->child[1];
    double divisor = B3_supportsFloatingPointRounding() && B3Value_hasDouble(right) ? powerOfTwoDivisorForDoubleMod(B3Value_asDouble(right)) : 0;
    if (!divisor)
        return false;
    B3Value *product;
    if (divisor == 1)
        product = insert1(m, B3_FTrunc, left);
    else {
        B3Value *quotient = insert1(m, B3_FTrunc, insert2(m, B3_Mul, left, insertDouble(m, 1 / divisor)));
        product = insert2(m, B3_Mul, quotient, insertDouble(m, divisor));
    }
    B3Value *remainder = insert2(m, B3_Sub, left, product);
    B3Value *bits = insert1(m, B3_BitwiseCast, left), *signMask = insertValue(m, B3Procedure_addInt64Constant(m->proc, m->origin, INT64_MIN));
    B3Value *signBit = insert1(m, B3_BitwiseCast, insert2(m, B3_BitAnd, bits, signMask));
    replaceWith(m, insert2(m, B3_BitOr, remainder, signBit));
    return true;
}

static B3Value *appendInt32RoundTrip(MacroLowering *m, B3BasicBlock *block, B3Value *input)
{
    B3PatchpointValue *patchpoint = (B3PatchpointValue *)B3BasicBlock_appendValue(m->proc, block, B3Procedure_add(m->proc, B3Kind_make(B3_Patchpoint), B3_Int32, m->origin, 0, NULL));
    B3StackmapValue_append(m->proc, &patchpoint->stackmap, input, B3ValueRep_make(B3ValueRep_SomeRegister));
    patchpoint->effects = (B3Effects){ 0 };
    B3StackmapValue_setGenerator(&patchpoint->stackmap, B3LowerMacros_truncateDoubleToInt32, NULL);
    return append(m, block, B3_IToD, &patchpoint->stackmap.base, NULL);
}

static B3Value *appendIsPositiveInt32(MacroLowering *m, B3BasicBlock *block, B3Value *v, B3Value *zero)
{
    B3Value *isInt = append(m, block, B3_Equal, v, appendInt32RoundTrip(m, block, v));
    return append(m, block, B3_BitAnd, isInt, append(m, block, B3_GreaterThan, v, zero));
}

/// arm64: two positive whole numbers of 32 bits are divided, everything else calls fmod().
static void lowerDoubleModOnARM64(MacroLowering *m)
{
    B3Value *left = m->value->child[0], *right = m->value->child[1];
    B3BasicBlock *before = split(m), *fastCase = newBlock(m), *slowCase = newBlock(m);
    B3BasicBlock_replaceLastWithNew(m->proc, before, B3Kind_make(B3_Nop), m->origin, NULL);
    B3Value *zero = B3BasicBlock_appendValue(m->proc, before, B3Procedure_addDoubleConstant(m->proc, m->origin, 0));
    B3Value *leftOK = appendIsPositiveInt32(m, before, left, zero), *rightOK = appendIsPositiveInt32(m, before, right, zero);
    B3BasicBlock_setSuccessors(before, B3FrequentedBlock_normal(fastCase), B3FrequentedBlock_rare(slowCase));
    append(m, before, B3_Branch, append(m, before, B3_BitAnd, leftOK, rightOK), NULL);

    B3Value *quotient = append(m, fastCase, B3_FTrunc, append(m, fastCase, B3_Div, left, right), NULL);
    B3Value *remainder = append(m, fastCase, B3_Sub, left, append(m, fastCase, B3_Mul, quotient, right));
    B3Value *isNotNegative = append(m, fastCase, B3_GreaterEqual, remainder, zero), *isLessThanRight = append(m, fastCase, B3_LessThan, remainder, right);
    B3Value *isValid = append(m, fastCase, B3_BitAnd, isNotNegative, isLessThanRight);
    B3Value *fastResult = appendUpsilon(m, fastCase, remainder);
    B3BasicBlock_setSuccessors(fastCase, B3FrequentedBlock_normal(m->block), B3FrequentedBlock_rare(slowCase));
    append(m, fastCase, B3_Branch, isValid, NULL);

    B3Value *function = B3BasicBlock_appendValue(m->proc, slowCase, B3Procedure_addPointerConstant(m->proc, m->origin, (const void *)(double (*)(double, double))fmod));
    B3Value *slowResult = appendUpsilon(m, slowCase, B3BasicBlock_appendValue(m->proc, slowCase, B3Procedure_addPureCall(m->proc, m->origin, B3_Double, function, left, right)));
    appendJumpTo(m, slowCase, m->block);
    replaceWithPhiOf(m, before, 2, (B3Value *const[]){ fastResult, slowResult });
}

static B3Value *insertFmod(MacroLowering *m, B3Value *left, B3Value *right)
{
    B3Value *function = insertValue(m, B3Procedure_addPointerConstant(m->proc, m->origin, (const void *)(double (*)(double, double))fmod));
    return insertValue(m, B3Procedure_addPureCall(m->proc, m->origin, B3_Double, function, left, right));
}

static void lowerMod(MacroLowering *m)
{
    B3Value *v = m->value;
    if (v->kind.isChill) {
        if (B3_isARM64)
            lowerChillModOnARM64(m);
        else
            makeDivisionChill(m, B3_Mod);
    } else if (v->type == B3_Double) {
        if (lowerDoubleModByPowerOfTwo(m))
            return;
        if (B3_isARM64)
            lowerDoubleModOnARM64(m);
        else
            replaceWith(m, insertFmod(m, v->child[0], v->child[1]));
    } else if (v->type == B3_Float) {
        B3Value *left = insert1(m, B3_FloatToDouble, v->child[0]), *right = insert1(m, B3_FloatToDouble, v->child[1]);
        replaceWith(m, insert1(m, B3_DoubleToFloat, insertFmod(m, left, right)));
    } else if (B3_isARM64)
        subtractQuotient(m, B3Kind_chill(B3_Div));
}

/// x64: its minimum and maximum give the second operand for two zeros and for NaN, so equal and unordered operands go ways of their own.
static void lowerMinOrMax(MacroLowering *m)
{
    bool isMax = m->value->kind.opcode == B3_FMax;
    B3Value *a = m->value->child[0], *b = m->value->child[1], *isEqualValue = insert2(m, B3_Equal, a, b);
    B3BasicBlock *before = split(m), *isEqual = newBlock(m), *notEqual = newBlock(m), *isLessThan = newBlock(m), *notLessThan = newBlock(m), *isGreaterThan = newBlock(m), *isNaN = newBlock(m);

    B3BasicBlock_replaceLastWithNew(m->proc, before, B3Kind_make(B3_Branch), m->origin, isEqualValue);
    B3BasicBlock_setSuccessors(before, B3FrequentedBlock_normal(isEqual), B3FrequentedBlock_normal(notEqual));
    append(m, notEqual, B3_Branch, append(m, notEqual, B3_LessThan, a, b), NULL);
    B3BasicBlock_setSuccessors(notEqual, B3FrequentedBlock_normal(isLessThan), B3FrequentedBlock_normal(notLessThan));
    append(m, notLessThan, B3_Branch, append(m, notLessThan, B3_GreaterThan, a, b), NULL);
    B3BasicBlock_setSuccessors(notLessThan, B3FrequentedBlock_normal(isGreaterThan), B3FrequentedBlock_normal(isNaN));

    B3Value *lessResult = appendUpsilon(m, isLessThan, isMax ? b : a);
    appendJumpTo(m, isLessThan, m->block);
    B3Value *greaterResult = appendUpsilon(m, isGreaterThan, isMax ? a : b);
    appendJumpTo(m, isGreaterThan, m->block);
    B3Value *equalResult = appendUpsilon(m, isEqual, append(m, isEqual, isMax ? B3_BitAnd : B3_BitOr, a, b));
    appendJumpTo(m, isEqual, m->block);
    B3Value *nanResult = appendUpsilon(m, isNaN, append(m, isNaN, B3_Add, a, b));
    appendJumpTo(m, isNaN, m->block);
    replaceWithPhiOf(m, before, 4, (B3Value *const[]){ lessResult, greaterResult, equalResult, nanResult });
}

static void buildTable(MacroLowering *m, const SwitchCase *cases, uint32_t count, B3FrequentedBlock fallThrough, uint64_t range, B3BasicBlock *before)
{
    B3Procedure *p = m->proc;
    B3Value *child = m->value->child[0];
    B3Type type = child->type;
    uint32_t tableSize = (uint32_t)range + 1;
    B3Value *index = append(m, before, B3_Sub, child, appendInt(m, before, type, cases[0].value));
    B3Value *fallThroughIndex = appendInt(m, before, type, tableSize - 1);
    B3Value *isOutside = append(m, before, B3_AboveEqual, index, fallThroughIndex);
    index = B3BasicBlock_appendNew(p, before, B3Kind_make(B3_Select), m->origin, isOutside, fallThroughIndex, index);
    if (type == B3_Int32)
        index = append(m, before, B3_ZExt32, index, NULL);

    B3JumpTable *t = Arena_allocate(p->arena, sizeof *t);
    *t = (B3JumpTable){ B3Procedure_addDataSection(p, tableSize * sizeof *t->table), tableSize, count, Arena_allocate(p->arena, count * sizeof *t->handledIndices) };
    B3Value *table = B3BasicBlock_appendValue(p, before, B3Procedure_addPointerConstant(p, m->origin, t->table));
    B3Value *shifted = append(m, before, B3_Shl, index, appendInt(m, before, B3_Int32, __builtin_ctz(sizeof *t->table)));
    B3Value *address = append(m, before, B3_Add, shifted, table);
    B3MemoryValue *load = (B3MemoryValue *)B3BasicBlock_appendValue(p, before, B3Procedure_add(p, B3Kind_make(B3_Load), B3_Int64, m->origin, 1, &address));
    load->controlDependent = false;
    load->isImmutable = true;

    B3Kind kind = B3Kind_make(B3_Patchpoint);
    kind.isCloningForbidden = 1;
    B3PatchpointValue *patchpoint = (B3PatchpointValue *)B3BasicBlock_appendValue(p, before, B3Procedure_add(p, kind, B3_Void, m->origin, 0, NULL));
    patchpoint->effects = (B3Effects){ .terminal = true };
    B3StackmapValue_append(p, &patchpoint->stackmap, &load->base, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_clobber(&patchpoint->stackmap, RegisterSet_macroClobberedGPRs());
    B3StackmapValue_setGenerator(&patchpoint->stackmap, B3JumpTable_generate, t);

    B3BasicBlock_clearSuccessors(before);
    for (uint32_t i = 0; i < count; i++) {
        B3BasicBlock_appendSuccessor(before, cases[i].target);
        t->handledIndices[i] = (uint32_t)((uint64_t)cases[i].value - (uint64_t)cases[0].value);
        B3_check(!i || t->handledIndices[i] != t->handledIndices[i - 1], "a Switch has a case twice");
    }
    B3BasicBlock_appendSuccessor(before, fallThrough);
}

typedef struct SwitchCases { const SwitchCase *cases; uint32_t size; B3FrequentedBlock fallThrough; } SwitchCases;

static bool isBehind(const SwitchCases *s, uint32_t i) { return (uint64_t)s->cases[i].value + 1 == (uint64_t)s->cases[i + 1].value; }

/// `hardStart`: whoever comes here is no smaller than the first case. BinarySwitch without its randomness.
static void recursivelyBuildSwitch(MacroLowering *m, const SwitchCases *s, uint32_t start, bool hardStart, uint32_t end, B3BasicBlock *before)
{
    enum { minCasesForTable = 7, densityLimit = 4, leafThreshold = 3 };
    const SwitchCase *cases = s->cases;
    B3Value *child = m->value->child[0];
    uint32_t size = end - start;
    if (size >= minCasesForTable) {
        int64_t range;
        bool overflows = __builtin_sub_overflow(cases[end - 1].value, cases[start].value, &range) || __builtin_add_overflow(range, 1, &range);
        if (!overflows && range < UINT32_MAX && (uint64_t)range / size < densityLimit) {
            buildTable(m, cases + start, size, s->fallThrough, (uint64_t)range, before);
            return;
        }
    }
    if (size <= leafThreshold) {
        bool allConsecutive = false;
        if ((hardStart || (start && isBehind(s, start - 1))) && end < s->size && isBehind(s, end - 1)) {
            allConsecutive = true;
            for (uint32_t i = start; i + 1 < end; i++)
                allConsecutive &= isBehind(s, i);
        }
        uint32_t limit = allConsecutive ? size - 1 : size;
        for (uint32_t i = 0; i < limit; i++) {
            B3BasicBlock *nextCheck = B3BlockInsertionSet_insertAfter(&m->blockInsertionSet, m->block, m->block->frequency);
            B3Value *isCase = append(m, before, B3_Equal, child, appendInt(m, before, child->type, cases[start + i].value));
            append(m, before, B3_Branch, isCase, NULL);
            B3BasicBlock_setSuccessors(before, cases[start + i].target, B3FrequentedBlock_normal(nextCheck));
            before = nextCheck;
        }
        B3BasicBlock_setSuccessor(before, allConsecutive ? cases[end - 1].target : s->fallThrough);
        append(m, before, B3_Jump, NULL, NULL);
        return;
    }
    uint32_t median = start + size / 2;
    B3BasicBlock *left = B3BlockInsertionSet_insertAfter(&m->blockInsertionSet, m->block, m->block->frequency);
    B3BasicBlock *right = B3BlockInsertionSet_insertAfter(&m->blockInsertionSet, m->block, m->block->frequency);
    B3Value *isLeft = append(m, before, B3_LessThan, child, appendInt(m, before, child->type, cases[median].value));
    append(m, before, B3_Branch, isLeft, NULL);
    B3BasicBlock_setSuccessors(before, B3FrequentedBlock_normal(left), B3FrequentedBlock_normal(right));
    recursivelyBuildSwitch(m, s, start, hardStart, median, left);
    recursivelyBuildSwitch(m, s, median, true, end, right);
}

static int byCaseValue(const void *a, const void *b)
{
    int64_t x = ((const SwitchCase *)a)->value, y = ((const SwitchCase *)b)->value;
    return (x > y) - (x < y);
}

static void lowerSwitch(MacroLowering *m)
{
    const B3SwitchValue *v = (const B3SwitchValue *)m->value;
    B3_check(B3SwitchValue_hasFallThrough(v, m->block), "a Switch without a fall through");
    Arena scratch;
    Arena_begin(&scratch);
    uint32_t size = 0;
    SwitchCase *cases = Arena_allocate(&scratch, ((size_t)v->values.size + 1) * sizeof *cases);
    Vector_for(&v->values, i) {
        int64_t key = v->values.data[i];
        if (m->value->child[0]->type == B3_Int32 && (key < INT32_MIN || key > INT32_MAX))
            continue;
        cases[size++] = (SwitchCase){ key, m->block->successors.data[i] };
    }
    qsort(cases, size, sizeof *cases, byCaseValue);
    Vector_removeLast(&m->block->values);
    recursivelyBuildSwitch(m, &(SwitchCases){ cases, size, Vector_last(&m->block->successors) }, 0, false, size, m->block);
    B3Procedure_deleteValue(m->proc, m->value);
    B3BasicBlock_updatePredecessorsAfter(m->block);
    m->changed = true;
    Arena_end(&scratch);
}

/// x64 keeps loads in order by itself. The fence only tells the phases behind this one.
static void lowerDepend(MacroLowering *m)
{
    B3FenceValue *fence = (B3FenceValue *)insertValue(m, B3Procedure_add(m->proc, B3Kind_make(B3_Fence), B3_Void, m->origin, 0, NULL));
    fence->read = B3_HEAP_BOTTOM;
    fence->write = B3_HEAP_TOP;
    B3Value_replaceWithBottom(m->proc, m->value, m->index, &m->insertionSet);
    m->changed = true;
}

static bool isCanonicalWidth(Width width) { return width >= Width32; }

static int64_t maskFor(Width width) { return width == Width8 ? 0xff : 0xffff; }

static void signExtendResult(MacroLowering *m, Width width)
{
    replaceWith(m, insert1(m, width == Width8 ? B3_SExt8 : B3_SExt16, B3InsertionSet_insertClone(&m->insertionSet, m->index, m->value)));
}

static void lowerAtomicCAS(MacroLowering *m)
{
    B3Value *atomic = m->value;
    Width width = ((const B3MemoryValue *)atomic)->accessWidth;
    if (isCanonicalWidth(width))
        return;
    if (!B3_isX86) {
        B3Value *expected = atomic->child[0], *mask = B3InsertionSet_insertIntConstant(&m->insertionSet, m->index, expected->origin, expected->type, maskFor(width));
        atomic->child[0] = insert2(m, B3_BitAnd, expected, mask);
        m->changed = true;
    }
    if (atomic->kind.opcode == B3_AtomicStrongCAS)
        signExtendResult(m, width);
}

static void addTheOpposite(MacroLowering *m)
{
    m->changed = true;
    m->value->kind.opcode = B3_AtomicXchgAdd;
    m->value->child[0] = insert1(m, B3_Neg, m->value->child[0]);
}

/// The upper bits of a narrow result are garbage on x64 and zero or the operand's on arm64.
static void lowerAtomicXchg(MacroLowering *m)
{
    B3Value *v = m->value;
    if (B3_isX86) {
        if (v->kind.opcode == B3_AtomicXchgSub && m->useCounts.counts[v->index].numUses)
            addTheOpposite(m);
        B3Opcode o = v->kind.opcode;
        if (o == B3_AtomicXchgAnd || o == B3_AtomicXchgOr || o == B3_AtomicXchgSub || o == B3_AtomicXchgXor)
            return;
    }
    if (B3_isARM64 && CPUFeatures_supported() & CPU_ARM64_LSE && v->kind.opcode == B3_AtomicXchgSub)
        addTheOpposite(m);
    Width width = ((const B3MemoryValue *)v)->accessWidth;
    if (!isCanonicalWidth(width))
        signExtendResult(m, width);
}

/// arm64: a narrow load that acquires extends the sign.
static void lowerNarrowLoad(MacroLowering *m)
{
    B3MemoryValue *memory = (B3MemoryValue *)m->value;
    if (B3_isX86 || !B3MemoryValue_hasFence(memory))
        return;
    B3Value *load = B3InsertionSet_insertClone(&m->insertionSet, m->index, &memory->base);
    load->kind.opcode = memory->base.kind.opcode == B3_Load8Z ? B3_Load8S : B3_Load16S;
    B3Value *mask = B3InsertionSet_insertIntConstant(&m->insertionSet, m->index, m->origin, B3_Int32, maskFor(memory->accessWidth));
    replaceWith(m, insert2(m, B3_BitAnd, load, mask));
}

enum { Whole, I8x16, I16x8, I32x4, I64x2, F32x4, F64x2 };

static B3Value *vectorBits(MacroLowering *m, uint64_t bits)
{
    B3ConstValue *v = (B3ConstValue *)B3Procedure_add(m->proc, B3Kind_make(B3_Const128), B3_V128, m->origin, 0, NULL);
    v->v128[0] = v->v128[1] = bits;
    return insertValue(m, &v->base);
}

static B3Value *vectorOp(MacroLowering *m, B3Opcode opcode, uint8_t lane, B3Value *a, B3Value *b)
{
    B3SIMDValue *v = (B3SIMDValue *)B3Procedure_add(m->proc, B3Kind_make(opcode), B3_V128, m->origin, 2, (B3Value *[]){ a, b });
    v->lane = lane;
    if (opcode == B3_VectorShr)
        v->signMode = 2;
    return insertValue(m, &v->base);
}

static void lowerVectorOnX64(MacroLowering *m)
{
    B3Value *v = m->value;
    B3Opcode opcode = v->kind.opcode;
    uint8_t lane = ((B3SIMDValue *)v)->lane;
    B3Value *a = v->child[0];
    switch (opcode) {
    case B3_VectorPopcnt: {
        static const uint64_t masks[] = { UINT64_C(0x5555555555555555), UINT64_C(0x3333333333333333), UINT64_C(0x0f0f0f0f0f0f0f0f) };
        for (unsigned i = 0; i < 3; i++) {
            B3Value *mask = vectorBits(m, masks[i]);
            B3Value *amount = B3InsertionSet_insertIntConstant(&m->insertionSet, m->index, m->origin, B3_Int32, 1 << i);
            B3Value *shifted = vectorOp(m, B3_VectorShr, I16x8, a, amount);
            B3Value *low = vectorOp(m, B3_VectorAnd, Whole, a, mask);
            B3Value *high = vectorOp(m, B3_VectorAnd, Whole, shifted, mask);
            a = vectorOp(m, B3_VectorAdd, I8x16, low, high);
        }
        break;
    }
    case B3_VectorNeg:
        if (lane == F32x4 || lane == F64x2)
            a = vectorOp(m, B3_VectorXor, Whole, a, vectorBits(m, lane == F32x4 ? UINT64_C(0x8000000080000000) : UINT64_C(0x8000000000000000)));
        else
            a = vectorOp(m, B3_VectorSub, lane, vectorBits(m, 0), a);
        break;
    case B3_VectorNotEqual:
        a = vectorOp(m, B3_VectorEqual, lane, a, v->child[1]);
        [[fallthrough]];
    case B3_VectorNot:
        a = vectorOp(m, B3_VectorXor, Whole, a, vectorBits(m, UINT64_MAX));
        break;
    case B3_VectorAbove:
    case B3_VectorBelow: {
        static const uint64_t bias[] = { 0, UINT64_C(0x8080808080808080), UINT64_C(0x8000800080008000), UINT64_C(0x8000000080000000), UINT64_C(0x8000000000000000) };
        B3_check(lane >= I8x16 && lane <= I64x2, "unsigned comparison lane");
        B3Value *sign = vectorBits(m, bias[lane]);
        a = vectorOp(m, B3_VectorXor, Whole, a, sign);
        B3Value *b = vectorOp(m, B3_VectorXor, Whole, v->child[1], sign);
        a = opcode == B3_VectorAbove ? vectorOp(m, B3_VectorGreaterThan, lane, a, b) : vectorOp(m, B3_VectorGreaterThan, lane, b, a);
        break;
    }
    case B3_VectorGreaterThanOrEqual:
    case B3_VectorLessThanOrEqual: {
        B3Value *b = v->child[1];
        B3Value *equal = vectorOp(m, B3_VectorEqual, lane, a, b);
        B3Value *greater = opcode == B3_VectorGreaterThanOrEqual ? vectorOp(m, B3_VectorGreaterThan, lane, a, b) : vectorOp(m, B3_VectorGreaterThan, lane, b, a);
        a = vectorOp(m, B3_VectorOr, Whole, equal, greater);
        break;
    }
    default:
        return;
    }
    replaceWith(m, a);
}

static void lowerValue(MacroLowering *m)
{
    switch ((B3Opcode)m->value->kind.opcode) {
    case B3_Mod:
        lowerMod(m);
        return;
    case B3_UMod:
        if (B3_isARM64)
            subtractQuotient(m, B3Kind_make(B3_UDiv));
        return;
    case B3_FMax: case B3_FMin:
        if (B3_isX86)
            lowerMinOrMax(m);
        return;
    case B3_Div:
        if (m->value->kind.isChill)
            makeDivisionChill(m, B3_Div);
        return;
    case B3_Switch:
        lowerSwitch(m);
        return;
    case B3_Depend:
        if (B3_isX86)
            lowerDepend(m);
        return;
    case B3_AtomicWeakCAS: case B3_AtomicStrongCAS:
        lowerAtomicCAS(m);
        return;
    case B3_AtomicXchgAdd: case B3_AtomicXchgAnd: case B3_AtomicXchgOr: case B3_AtomicXchgSub: case B3_AtomicXchgXor: case B3_AtomicXchg:
        lowerAtomicXchg(m);
        return;
    case B3_Load8Z: case B3_Load16Z:
        lowerNarrowLoad(m);
        return;
    B3_CASES_VECTOR:
        if (B3_isX86)
            lowerVectorOnX64(m);
        return;
    B3_CASES_CONSTANT:
    B3_CASES_STORE:
    B3_CASES_MEMORY_FILL:
    B3_CASES_COMPARE:
    B3_CASES_CONVERSION:
    B3_CASES_CHECK_MATH:
    case B3_Add: case B3_Sub: case B3_Mul: case B3_MulHigh: case B3_UMulHigh: case B3_BitAnd: case B3_BitOr: case B3_BitXor: case B3_Shl: case B3_SShr: case B3_ZShr: case B3_RotR:
    case B3_RotL: case B3_Identity: case B3_Opaque: case B3_Neg: case B3_PurifyNaN: case B3_Clz: case B3_Abs: case B3_Ceil: case B3_Floor: case B3_FTrunc: case B3_Sqrt: case B3_UDiv:
    case B3_Load8S: case B3_Load16S: case B3_Load: case B3_Nop: case B3_BottomTuple: case B3_Set: case B3_Get: case B3_SlotBase: case B3_ArgumentReg: case B3_FramePointer: case B3_Select:
    case B3_WasmAddress: case B3_MemoryMove: case B3_Fence: case B3_CCall: case B3_Patchpoint: case B3_Extract: case B3_Check: case B3_WasmBoundsCheck: case B3_Upsilon: case B3_Phi:
    case B3_Jump: case B3_Branch: case B3_EntrySwitch: case B3_Return: case B3_Oops:
        return;
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("lowerMacros");
}

bool B3_lowerMacros(B3Procedure *p)
{
    B3PhaseScope_begin(p, "B3::lowerMacros");
    B3_check(!p->hasQuirks, "lowerMacros ran already");
    MacroLowering m = { .proc = p, .blockInsertionSet.proc = p, .useCounts = B3UseCounts_new(p) };
    B3InsertionSet_init(&m.insertionSet, p);
    Vector_for(&p->blocks, b) {
        m.block = p->blocks.data[b];
        if (!m.block)
            continue;
        for (m.index = 0; m.index < m.block->values.size; m.index++) {
            m.value = m.block->values.data[m.index];
            m.origin = m.value->origin;
            lowerValue(&m);
        }
        B3InsertionSet_execute(&m.insertionSet, m.block);
    }
    m.changed |= B3BlockInsertionSet_execute(&m.blockInsertionSet);
    if (m.changed) {
        B3Procedure_resetReachability(p);
        B3Procedure_invalidateCFG(p);
    }
    p->hasQuirks = true;
    B3PhaseScope_end(p);
    return m.changed;
}
