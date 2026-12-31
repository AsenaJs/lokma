/// JavaScriptCore: b3/B3LowerMacrosAfterOptimizations.cpp, B3BulkMemoryValue.cpp (BSD, two clauses). What would have hidden something from the rules of reduceStrength becomes what the
/// processor has. Written anew in C.
#include <math.h>
#include "B3Lowering.h"
#include "operations.h"
#include "options.h"
#include "value.h"

typedef struct MacroLowering {
    B3Procedure *proc;
    B3BlockInsertionSet blockInsertionSet;
    B3InsertionSet insertionSet;
    B3BasicBlock *block;
    uint32_t index;
    B3Value *value;
    B3Origin origin;
    bool changed;
} MacroLowering;

static B3Value *insert(MacroLowering *m, B3Opcode o, B3Value *a, B3Value *b, B3Value *c) { return B3InsertionSet_insertNew(&m->insertionSet, m->index, B3Kind_make(o), m->origin, a, b, c); }
static B3Value *insertValue(MacroLowering *m, B3Value *v) { return B3InsertionSet_insertValue(&m->insertionSet, m->index, v); }
static B3Value *insertBits(MacroLowering *m, B3Type type, uint64_t bits) { return insertValue(m, B3Procedure_addFPConstantBits(m->proc, m->origin, type, bits)); }
static B3Value *append(MacroLowering *m, B3BasicBlock *block, B3Opcode o, B3Value *a, B3Value *b) { return B3BasicBlock_appendNew(m->proc, block, B3Kind_make(o), m->origin, a, b, NULL); }
static B3Value *appendInt(MacroLowering *m, B3BasicBlock *block, B3Type type, int64_t value) { return B3BasicBlock_appendIntConstant(m->proc, block, m->origin, type, value); }
static B3BasicBlock *newBlock(MacroLowering *m) { return B3BlockInsertionSet_newBefore(&m->blockInsertionSet, m->block); }

static void appendJump(MacroLowering *m, B3BasicBlock *block, B3BasicBlock *target)
{
    append(m, block, B3_Jump, NULL, NULL);
    B3BasicBlock_setSuccessor(block, B3FrequentedBlock_normal(target));
}

static void lowerRounding(MacroLowering *m, double (*ofDouble)(double), float (*ofFloat)(float))
{
    if (B3_supportsFloatingPointRounding())
        return;
    B3Type type = m->value->type;
    B3_check(B3Type_isFloat(type), "rounding of this type");
    B3Value *function = insertValue(m, B3Procedure_addPointerConstant(m->proc, m->origin, type == B3_Double ? (const void *)ofDouble : (const void *)ofFloat));
    B3Value_replaceWithIdentity(m->value, insertValue(m, B3Procedure_addPureCall(m->proc, m->origin, type, function, m->value->child[0], NULL)));
}

static uint64_t signBitOf(B3Type type)
{
    B3_check(B3Type_isFloat(type), "the sign of this type");
    return type == B3_Double ? UINT64_C(1) << 63 : UINT64_C(1) << 31;
}

static void lowerPurifyNaN(MacroLowering *m)
{
    B3Value *input = m->value->child[0];
    B3Value *pureNaN = insertBits(m, m->value->type, m->value->type == B3_Double ? PNaN_BITS : UINT64_C(0x7fc00000));
    B3Value *compare = insert(m, B3_Equal, input, input, NULL);
    B3Value_replaceWithIdentity(m->value, insert(m, B3_Select, compare, input, pureNaN));
}

static void lowerRotL(MacroLowering *m)
{
    if (!B3_isARM64)
        return;
    B3Value *amount = m->value->child[1], *newShift;
    if (B3Value_hasInt32(amount))
        newShift = insertValue(m, B3Procedure_addInt32Constant(m->proc, m->origin, (int32_t)((0u - (uint32_t)B3Value_asInt32(amount)) & (m->value->type == B3_Int64 ? 63 : 31))));
    else
        newShift = insert(m, B3_Neg, amount, NULL, NULL);
    B3Value_replaceWithIdentity(m->value, insert(m, B3_RotR, m->value->child[0], newShift, NULL));
}

static uint32_t bytesForWidth(Width width) { return 1u << width; }
static Width widthForBytes(uint64_t bytes) { return (Width)__builtin_ctzll(bytes); }
static uint64_t maskForWidth(Width width) { return width >= Width64 ? UINT64_MAX : (UINT64_C(1) << 8 * bytesForWidth(width)) - 1; }
static Width fillWidth(const B3Value *memoryFill) { return (Width)(memoryFill->kind.opcode - B3_MemoryFill8); }

static void appendStore(MacroLowering *m, B3BasicBlock *block, Width width, B3Value *v, B3Value *pointer, int32_t offset, B3HeapRange range)
{
    B3Opcode o = width == Width8 ? B3_Store8 : width == Width16 ? B3_Store16 : B3_Store;
    B3MemoryValue *store = (B3MemoryValue *)B3BasicBlock_appendValue(m->proc, block, B3Procedure_add(m->proc, B3Kind_make(o), B3_Void, m->origin, 2, (B3Value *const[]){ v, pointer }));
    store->offset = offset;
    store->range = range;
}

static B3Value *appendLoad(MacroLowering *m, B3BasicBlock *block, Width width, B3Value *pointer, int32_t offset, B3HeapRange range)
{
    B3Opcode o = width == Width8 ? B3_Load8Z : width == Width16 ? B3_Load16Z : B3_Load;
    B3Type type = width == Width128 ? B3_V128 : width == Width64 ? B3_Int64 : B3_Int32;
    B3MemoryValue *load = (B3MemoryValue *)B3BasicBlock_appendValue(m->proc, block, B3Procedure_add(m->proc, B3Kind_make(o), type, m->origin, 1, &pointer));
    load->offset = offset;
    load->range = range;
    return &load->base;
}

/// Where control goes on when there are at least `limit` bytes, and when there are fewer, which leads straight to `belowTarget` if there is one. A constant decides here: the way that is never
/// taken is NULL, the other goes on in `block`.
typedef struct ByteCountBranch { B3BasicBlock *atLeast, *below; } ByteCountBranch;

static ByteCountBranch branchOnByteCount(MacroLowering *m, B3BasicBlock *block, B3Value *byteCount, uint64_t limit, B3BasicBlock *belowTarget)
{
    if (B3Value_hasInt(byteCount)) {
        if ((uint64_t)B3Value_asInt(byteCount) >= limit)
            return (ByteCountBranch){ block, NULL };
        if (!belowTarget)
            return (ByteCountBranch){ NULL, block };
        appendJump(m, block, belowTarget);
        return (ByteCountBranch){ NULL, NULL };
    }
    B3BasicBlock *atLeast = newBlock(m), *below = belowTarget ? belowTarget : newBlock(m);
    B3Value *condition = append(m, block, B3_AboveEqual, byteCount, appendInt(m, block, B3_Int64, (int64_t)limit));
    append(m, block, B3_Branch, condition, NULL);
    B3BasicBlock_setSuccessors(block, B3FrequentedBlock_normal(atLeast), B3FrequentedBlock_normal(below));
    return (ByteCountBranch){ atLeast, belowTarget ? NULL : below };
}

static void appendCall(MacroLowering *m, B3BasicBlock *block, const void *operation, uint32_t numArguments, B3Value *const *arguments)
{
    B3Value *children[5] = { B3BasicBlock_appendValue(m->proc, block, B3Procedure_addPointerConstant(m->proc, m->origin, operation)) };
    for (uint32_t i = 0; i < numArguments; i++)
        children[1 + i] = arguments[i];
    B3Value *call = B3BasicBlock_appendValue(m->proc, block, B3Procedure_add(m->proc, B3Kind_make(B3_CCall), B3_Void, m->origin, 1 + numArguments, children));
    ((B3CCallValue *)call)->effects = B3Value_effects(m->value);
}

static B3BasicBlock *splitForBulk(MacroLowering *m)
{
    B3BasicBlock *before = B3BlockInsertionSet_splitForward(&m->blockInsertionSet, m->block, &m->index, &m->insertionSet, __builtin_nan(""));
    B3BasicBlock_replaceLastWithNew(m->proc, before, B3Kind_make(B3_Nop), m->origin, NULL);
    return before;
}

static void finishBulk(MacroLowering *m, B3BasicBlock *before)
{
    B3Value_replaceWithNop(m->value);
    B3BasicBlock_updatePredecessorsAfter(before);
    m->changed = true;
}

/// A chunk from the head and one from the tail, both loaded before either is stored: together they cover every count from `size` to twice that.
static void moveChunks(MacroLowering *m, B3BasicBlock *block, uint32_t size, uint32_t elementSize, B3Value *sourceEnd, B3Value *destinationEnd)
{
    const B3BulkMemoryValue *memoryMove = (const B3BulkMemoryValue *)m->value;
    B3Value *destination = m->value->child[0], *source = m->value->child[1], *heads[2], *tails[2];
    bool isInHalves = size == 16 && !m->proc->usesSIMD;
    uint32_t chunk = isInHalves ? 8 : size, count = isInHalves ? 2 : 1, numTails = isInHalves || size > elementSize ? count : 0;
    Width width = widthForBytes(chunk);
    for (uint32_t i = 0; i < count; i++) {
        heads[i] = appendLoad(m, block, width, source, (int32_t)(i * chunk), memoryMove->readRange);
        if (numTails)
            tails[i] = appendLoad(m, block, width, sourceEnd, (int32_t)(i * chunk) - (int32_t)size, memoryMove->readRange);
    }
    for (uint32_t i = 0; i < count; i++)
        appendStore(m, block, width, heads[i], destination, (int32_t)(i * chunk), memoryMove->writeRange);
    for (uint32_t i = 0; i < numTails; i++)
        appendStore(m, block, width, tails[i], destinationEnd, (int32_t)(i * chunk) - (int32_t)size, memoryMove->writeRange);
}

static void lowerMemoryMove(MacroLowering *m)
{
    enum { maxInlineByteCount = 32 };
    bool isGCSafe = ((const B3BulkMemoryValue *)m->value)->isGCSafe;
    B3Value *destination = m->value->child[0], *source = m->value->child[1], *byteCount = m->value->child[2];
    uint32_t elementSize = isGCSafe ? sizeof(uint64_t) : 1;
    B3_check(!isGCSafe || !B3Value_hasInt(byteCount) || !((uint64_t)B3Value_asInt(byteCount) % sizeof(uint64_t)), "a move for the collector that is no whole number of words");
    B3BasicBlock *before = splitForBulk(m), *done = m->block;

    ByteCountBranch ways = branchOnByteCount(m, before, byteCount, maxInlineByteCount + 1, NULL);
    if (ways.atLeast) {
        appendCall(m, ways.atLeast, isGCSafe ? (const void *)operationGCSafeMemoryMove : (const void *)operationMemoryMove, 3, (B3Value *const[]){ destination, source, byteCount });
        appendJump(m, ways.atLeast, done);
    }
    if (ways.below) {
        B3Value *sourceEnd = append(m, ways.below, B3_Add, source, byteCount), *destinationEnd = append(m, ways.below, B3_Add, destination, byteCount);
        B3BasicBlock *check = ways.below;
        for (uint32_t size = 16; check && size >= elementSize; size /= 2) {
            ByteCountBranch next = branchOnByteCount(m, check, byteCount, size, size > elementSize ? NULL : done);
            if (next.atLeast) {
                moveChunks(m, next.atLeast, size, elementSize, sourceEnd, destinationEnd);
                appendJump(m, next.atLeast, done);
            }
            check = next.below;
        }
        B3_check(!check, "a move that goes nowhere");
    }
    finishBulk(m, before);
}

/// BulkMemoryValue::splatFillPattern(): the pattern as often as it fits into `storeWidth`.
static B3Value *splatFillPattern(MacroLowering *m, B3BasicBlock *block, Width storeWidth)
{
    Width elementWidth = fillWidth(m->value);
    B3Value *pattern = m->value->child[1];
    if (storeWidth == elementWidth)
        return pattern;
    uint64_t elementMask = maskForWidth(elementWidth), splatMultiplier = UINT64_MAX / elementMask;
    if (B3Value_hasInt(pattern)) {
        uint64_t splat = ((uint64_t)B3Value_asInt(pattern) & elementMask) * splatMultiplier;
        if (storeWidth != Width128)
            return appendInt(m, block, storeWidth == Width64 ? B3_Int64 : B3_Int32, (int64_t)splat);
        B3ConstValue *constant = (B3ConstValue *)B3Procedure_add(m->proc, B3Kind_make(B3_Const128), B3_V128, m->origin, 0, NULL);
        constant->v128[0] = constant->v128[1] = splat;
        return B3BasicBlock_appendValue(m->proc, block, &constant->base);
    }
    if (storeWidth == Width128)
        B3_unreachable("lowerMacrosAfterOptimizations: VectorSplat of a pattern, of WebAssembly, is not written");
    B3_check(pattern->type == B3_Int32, "the pattern of a MemoryFill");
    B3Value *element = pattern;
    if (elementWidth < Width32)
        element = append(m, block, B3_BitAnd, pattern, appendInt(m, block, B3_Int32, (int64_t)elementMask));
    if (storeWidth == Width64) {
        B3Value *wide = append(m, block, B3_ZExt32, element, NULL);
        return append(m, block, B3_Mul, wide, appendInt(m, block, B3_Int64, (int64_t)splatMultiplier));
    }
    return append(m, block, B3_Mul, element, appendInt(m, block, B3_Int32, (int32_t)splatMultiplier));
}

/// The byte that the whole pattern consists of, or -1.
static int32_t repeatedFillByte(const B3Value *memoryFill)
{
    const B3ConstValue *pattern = (const B3ConstValue *)memoryFill->child[1];
    Width width = fillWidth(memoryFill);
    uint64_t bits;
    if (pattern->base.kind.opcode == B3_Const128) {
        if (pattern->v128[0] != pattern->v128[1])
            return -1;
        bits = pattern->v128[0];
        width = Width64;
    } else if (B3Value_hasInt(&pattern->base))
        bits = (uint64_t)B3Value_asInt(&pattern->base);
    else
        return -1;
    uint64_t byte = bits & 0xff;
    return (bits & maskForWidth(width)) == (byte * UINT64_C(0x0101010101010101) & maskForWidth(width)) ? (int32_t)byte : -1;
}

static void emitMemoryFillCall(MacroLowering *m, B3BasicBlock *block, B3Value *byteCount)
{
    B3Value *v = m->value, *destination = v->child[0], *pattern = v->child[1], *count = v->child[2];
    bool isGCSafe = ((const B3BulkMemoryValue *)v)->isGCSafe;
    int32_t byte = fillWidth(v) > Width8 && !isGCSafe ? repeatedFillByte(v) : -1;
    if (byte >= 0) {
        B3Value *constant = appendInt(m, block, B3_Int32, byte);
        appendCall(m, block, (const void *)operationMemoryFill8, 3, (B3Value *const[]){ destination, constant, byteCount });
        return;
    }
    if (v->kind.opcode == B3_MemoryFill128) {
        const B3ConstValue *constant = (const B3ConstValue *)pattern;
        if (pattern->kind.opcode != B3_Const128)
            B3_unreachable("lowerMacrosAfterOptimizations: VectorExtractLane of a pattern, of WebAssembly, is not written");
        B3Value *lane0 = appendInt(m, block, B3_Int64, (int64_t)constant->v128[0]), *lane1 = appendInt(m, block, B3_Int64, (int64_t)constant->v128[1]);
        appendCall(m, block, (const void *)operationMemoryFill128, 4, (B3Value *const[]){ destination, lane0, lane1, count });
        return;
    }
    Width width = fillWidth(v);
    const void *operation = width == Width8 ? (const void *)operationMemoryFill8 : width == Width16 ? (const void *)operationMemoryFill16
        : width == Width32 ? (const void *)operationMemoryFill32 : isGCSafe ? (const void *)operationGCSafeMemoryFill64 : (const void *)operationMemoryFill64;
    appendCall(m, block, operation, 3, (B3Value *const[]){ destination, pattern, count });
}

/// Two stores for each turn; the last two end exactly at the end, over what is there already.
static void fillInLoop(MacroLowering *m, B3BasicBlock *loopPreheader, Width unitWidth, B3Value *pattern, B3Value *end)
{
    B3Procedure *p = m->proc;
    B3HeapRange range = ((const B3BulkMemoryValue *)m->value)->writeRange;
    int32_t unitSize = (int32_t)bytesForWidth(unitWidth);
    B3BasicBlock *loopBody = newBlock(m), *loopExit = newBlock(m);
    B3Value *last = append(m, loopPreheader, B3_Sub, end, appendInt(m, loopPreheader, B3_Int64, 2 * unitSize));
    B3Value *initialCursor = B3BasicBlock_appendValue(p, loopPreheader, B3Procedure_addUpsilon(p, m->origin, m->value->child[0], NULL));
    appendJump(m, loopPreheader, loopBody);

    B3Value *cursor = B3BasicBlock_appendValue(p, loopBody, B3Procedure_add(p, B3Kind_make(B3_Phi), B3_Int64, m->origin, 0, NULL));
    ((B3UpsilonValue *)initialCursor)->phi = cursor;
    appendStore(m, loopBody, unitWidth, pattern, cursor, 0, range);
    appendStore(m, loopBody, unitWidth, pattern, cursor, unitSize, range);
    B3Value *nextCursor = append(m, loopBody, B3_Add, cursor, appendInt(m, loopBody, B3_Int64, 2 * unitSize));
    B3BasicBlock_appendValue(p, loopBody, B3Procedure_addUpsilon(p, m->origin, nextCursor, cursor));
    append(m, loopBody, B3_Branch, append(m, loopBody, B3_Below, nextCursor, last), NULL);
    B3BasicBlock_setSuccessors(loopBody, B3FrequentedBlock_normal(loopBody), B3FrequentedBlock_normal(loopExit));

    appendStore(m, loopExit, unitWidth, pattern, last, 0, range);
    appendStore(m, loopExit, unitWidth, pattern, last, unitSize, range);
    appendJump(m, loopExit, m->block);
}

static void lowerMemoryFill(MacroLowering *m)
{
    enum { maxInlineByteCount = 512 };
    B3Value *destination = m->value->child[0], *count = m->value->child[2];
    B3HeapRange range = ((const B3BulkMemoryValue *)m->value)->writeRange;
    uint32_t elementSize = bytesForWidth(fillWidth(m->value));
    Width unitWidth = fillWidth(m->value) == Width128 || m->proc->usesSIMD ? Width128 : Width64;
    uint32_t unitSize = bytesForWidth(unitWidth);
    B3BasicBlock *before = splitForBulk(m), *done = m->block;

    B3Value *byteCount = count;
    if (B3Value_hasInt(count) && (uint64_t)B3Value_asInt(count) <= UINT64_MAX / elementSize)
        byteCount = appendInt(m, before, B3_Int64, (int64_t)((uint64_t)B3Value_asInt(count) * elementSize));
    else if (elementSize > 1)
        byteCount = append(m, before, B3_Shl, count, appendInt(m, before, B3_Int32, __builtin_ctz(elementSize)));

    ByteCountBranch ways = branchOnByteCount(m, before, byteCount, maxInlineByteCount + 1, NULL);
    if (ways.atLeast) {
        emitMemoryFillCall(m, ways.atLeast, byteCount);
        appendJump(m, ways.atLeast, done);
    }
    if (ways.below) {
        B3Value *end = append(m, ways.below, B3_Add, destination, byteCount);
        ByteCountBranch wide = branchOnByteCount(m, ways.below, byteCount, unitSize, elementSize < unitSize ? NULL : done);
        if (wide.atLeast) {
            B3Value *pattern = splatFillPattern(m, wide.atLeast, unitWidth);
            ByteCountBranch pair = branchOnByteCount(m, wide.atLeast, byteCount, 2 * unitSize, NULL);
            if (pair.below) {
                appendStore(m, pair.below, unitWidth, pattern, destination, 0, range);
                appendStore(m, pair.below, unitWidth, pattern, end, -(int32_t)unitSize, range);
                appendJump(m, pair.below, done);
            }
            if (pair.atLeast)
                fillInLoop(m, pair.atLeast, unitWidth, pattern, end);
        }
        B3BasicBlock *check = wide.below;
        for (uint32_t size = unitSize / 2; check && size >= elementSize; size /= 2) {
            Width width = widthForBytes(size);
            ByteCountBranch next = branchOnByteCount(m, check, byteCount, size, size > elementSize ? NULL : done);
            if (next.atLeast) {
                B3Value *pattern = splatFillPattern(m, next.atLeast, width);
                appendStore(m, next.atLeast, width, pattern, destination, 0, range);
                if (size > elementSize)
                    appendStore(m, next.atLeast, width, pattern, end, -(int32_t)size, range);
                appendJump(m, next.atLeast, done);
            }
            check = next.below;
        }
        B3_check(!check, "a fill that goes nowhere");
    }
    finishBulk(m, before);
}

static void lowerValue(MacroLowering *m)
{
    B3Value *v = m->value;
    switch ((B3Opcode)v->kind.opcode) {
    case B3_Abs:
        if (B3_isX86)
            B3Value_replaceWithIdentity(v, insert(m, B3_BitAnd, v->child[0], insertBits(m, v->type, signBitOf(v->type) - 1), NULL));
        return;
    case B3_Ceil:
        lowerRounding(m, ceil, ceilf);
        return;
    case B3_Floor:
        lowerRounding(m, floor, floorf);
        return;
    case B3_FTrunc:
        lowerRounding(m, trunc, truncf);
        return;
    case B3_Neg:
        if (B3_isX86 && B3Type_isFloat(v->type))
            B3Value_replaceWithIdentity(v, insert(m, B3_BitXor, v->child[0], insertBits(m, v->type, signBitOf(v->type)), NULL));
        return;
    case B3_PurifyNaN:
        lowerPurifyNaN(m);
        return;
    case B3_RotL:
        lowerRotL(m);
        return;
    case B3_MemoryMove:
        lowerMemoryMove(m);
        return;
    B3_CASES_MEMORY_FILL:
        lowerMemoryFill(m);
        return;
    B3_CASES_CONSTANT:
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
    B3_CASES_COMPARE:
    B3_CASES_DIVISION:
    B3_CASES_CONVERSION:
    B3_CASES_CHECK_MATH:
    B3_CASES_TERMINAL:
    B3_CASES_VECTOR:
    case B3_Add: case B3_Sub: case B3_Mul: case B3_MulHigh: case B3_UMulHigh: case B3_FMax: case B3_FMin: case B3_BitAnd: case B3_BitOr: case B3_BitXor: case B3_Shl: case B3_SShr:
    case B3_ZShr: case B3_RotR: case B3_Identity: case B3_Opaque: case B3_Clz: case B3_Sqrt: case B3_Depend: case B3_Nop: case B3_BottomTuple: case B3_Set: case B3_Get: case B3_SlotBase:
    case B3_ArgumentReg: case B3_FramePointer: case B3_Select: case B3_WasmAddress: case B3_Fence: case B3_CCall: case B3_Patchpoint: case B3_Extract: case B3_Check:
    case B3_WasmBoundsCheck: case B3_Upsilon: case B3_Phi:
        return;
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("lowerMacrosAfterOptimizations");
}

static bool lowerMacrosImpl(B3Procedure *p)
{
    MacroLowering m = { .proc = p, .blockInsertionSet.proc = p };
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
    return m.changed;
}

bool B3_lowerMacrosAfterOptimizations(B3Procedure *p)
{
    B3PhaseScope_begin(p, "lowerMacrosAfterOptimizations");
    bool result = lowerMacrosImpl(p);
    if (Options.validateGraphAtEachPhase)
        B3_check(!lowerMacrosImpl(p), "lowerMacrosAfterOptimizations found something twice");
    B3PhaseScope_end(p);
    return result;
}
