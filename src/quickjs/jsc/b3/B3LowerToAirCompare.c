/// JavaScriptCore: b3/B3LowerToAir.cpp (BSD, two clauses). Written anew in C. Comparisons and what they go into (Branch, Check, Select), the checks of arithmetic, and atomics.
#include "B3LowerToAir.h"

#define append(...) lower_append(__VA_ARGS__)
#define appendTrapping(...) B3LowerToAir_appendInst(l, trapping(l, AirInst_of(l->code, __VA_ARGS__)))
/// Into another block than the one that is lowered.
#define appendTo(block, opcode, ...) AirBasicBlock_append((block), AirInst_of(l->code, (opcode), l->value, __VA_ARGS__))
#define appendTrappingTo(block, opcode, ...) AirBasicBlock_append((block), trapping(l, AirInst_of(l->code, (opcode), l->value, __VA_ARGS__)))
#define appendJumpTo(block) AirBasicBlock_append((block), AirInst_make(l->code, Air_Jump, l->value, 0, NULL))
#define tmp(v) lower_tmp(v)
#define isValidForm(...) Air_isValidFormOf(__VA_ARGS__)
#define canBeInternal(v) B3LowerToAir_canBeInternal(l, (v))
#define commitInternal(v) B3LowerToAir_commitInternal(l, (v))
#define isLocked(v) B3LowerToAir_isLocked(l, (v))
#define crossesInterference(v) B3LowerToAir_crossesInterference(l, (v))
#define imm(v) B3LowerToAir_imm(v)
#define immForInt(v) B3LowerToAir_immForInt(v)
#define isOpcode(v, o) ((v)->kind.opcode == (o))
#define newGPTmp() AirArg_tmp(AirCode_newTmp(l->code, GP))

static bool isImm(const B3Value *v) { return B3Value_hasInt(v) && AirArg_isValidImmForm(B3Value_asInt(v)); }
static AirInst trapping(const B3LowerToAir *l, AirInst inst)
{
    inst.effects |= l->value->kind.traps;
    return inst;
}

/// MacroAssembler::invert() and commute(). The order is that of the enums; the opposite of an ordered condition is unordered.
static RelationalCondition invert(RelationalCondition c)
{
    static const uint8_t opposite[] = {
        [Equal] = NotEqual, [NotEqual] = Equal, [Above] = BelowOrEqual, [AboveOrEqual] = Below, [Below] = AboveOrEqual, [BelowOrEqual] = Above, [GreaterThan] = LessThanOrEqual,
        [GreaterThanOrEqual] = LessThan, [LessThan] = GreaterThanOrEqual, [LessThanOrEqual] = GreaterThan,
    };
    return (RelationalCondition)opposite[c];
}
static DoubleCondition invertDouble(DoubleCondition c)
{
    static const uint8_t opposite[] = {
        [DoubleEqualAndOrdered] = DoubleNotEqualOrUnordered, [DoubleNotEqualAndOrdered] = DoubleEqualOrUnordered, [DoubleGreaterThanAndOrdered] = DoubleLessThanOrEqualOrUnordered,
        [DoubleGreaterThanOrEqualAndOrdered] = DoubleLessThanOrUnordered, [DoubleLessThanAndOrdered] = DoubleGreaterThanOrEqualOrUnordered,
        [DoubleLessThanOrEqualAndOrdered] = DoubleGreaterThanOrUnordered, [DoubleEqualOrUnordered] = DoubleNotEqualAndOrdered, [DoubleNotEqualOrUnordered] = DoubleEqualAndOrdered,
        [DoubleGreaterThanOrUnordered] = DoubleLessThanOrEqualAndOrdered, [DoubleGreaterThanOrEqualOrUnordered] = DoubleLessThanAndOrdered,
        [DoubleLessThanOrUnordered] = DoubleGreaterThanOrEqualAndOrdered, [DoubleLessThanOrEqualOrUnordered] = DoubleGreaterThanAndOrdered,
    };
    return (DoubleCondition)opposite[c];
}
static RelationalCondition commute(RelationalCondition c)
{
    static const uint8_t flipped[] = {
        [Equal] = Equal, [NotEqual] = NotEqual, [Above] = Below, [AboveOrEqual] = BelowOrEqual, [Below] = Above, [BelowOrEqual] = AboveOrEqual, [GreaterThan] = LessThan,
        [GreaterThanOrEqual] = LessThanOrEqual, [LessThan] = GreaterThan, [LessThanOrEqual] = GreaterThanOrEqual,
    };
    return (RelationalCondition)flipped[c];
}
/// Equal and NotEqual are both.
static bool isSignedCond(RelationalCondition c) { return c <= NotEqual || c >= GreaterThan; }
static bool isUnsignedCond(RelationalCondition c) { return c <= BelowOrEqual; }

typedef enum Signedness { IsUnsigned, IsSigned } Signedness;
static bool isRepresentableAs(Width width, Signedness signedness, int64_t value)
{
    switch (width) {
    case Width8: return signedness == IsSigned ? (int8_t)value == value : (uint8_t)value == value;
    case Width16: return signedness == IsSigned ? (int16_t)value == value : (uint16_t)value == value;
    case Width32: return signedness == IsSigned ? (int32_t)value == value : (uint32_t)value == value;
    case Width64: return true;
    case Width128: break;
    }
    B3_check(false, "no number has this width");
    return false;
}

/// createGenericCompare(). Its six functors are one here, which looks its opcodes up by the client. A client asks for forms and takes the operands only when it has found one; `false` means
/// that nothing was consumed.
typedef enum CompareClient { ForBranch, ForCompare, ForSelect } CompareClient;
typedef enum CompareFamily { OfRelation, OfTest, OfDouble, OfFloat, OfDoubleWithZero, OfFloatWithZero } CompareFamily;
typedef struct GenericCompare {
    B3LowerToAir *l;
    CompareClient client;
    /// What is looked at. It goes down into the operands while they can be fused.
    B3Value *value;
    /// Nothing that was fused so far has another user, so loads may be fused too. Once false the children of whatever is fused by sharing must not be locked.
    bool canCommitInternal;
    bool inverted;
} GenericCompare;

/// MoveConditionallyConfig, and the opcodes that JavaScriptCore writes into createBranch() and createCompare(). Air_Oops: this client has none of this width.
static AirOpcode opcodeFor(const GenericCompare *g, CompareFamily family, Width width)
{
    static const AirOpcode plain[2][6] = {
        [ForBranch] = { Air_Oops, Air_Oops, Air_BranchDouble, Air_BranchFloat, Air_BranchDoubleWithZero, Air_BranchFloatWithZero },
        [ForCompare] = { Air_Oops, Air_Oops, Air_CompareDouble, Air_CompareFloat, Air_CompareDoubleWithZero, Air_CompareFloatWithZero },
    };
    static const AirOpcode moves[2][6] = {
        { Air_Oops, Air_Oops, Air_MoveDoubleConditionallyDouble, Air_MoveDoubleConditionallyFloat, Air_MoveDoubleConditionallyDoubleWithZero, Air_MoveDoubleConditionallyFloatWithZero },
        { Air_Oops, Air_Oops, Air_MoveConditionallyDouble, Air_MoveConditionallyFloat, Air_MoveConditionallyDoubleWithZero, Air_MoveConditionallyFloatWithZero },
    };
    bool isInt = B3Type_isInt(g->l->value->type), is64 = width == Width64;
    B3_check(width != Width128, "a comparison of vectors");
    if (family > OfTest)
        return g->client == ForSelect ? moves[isInt][family] : plain[g->client][family];
    if (width == Width8 && g->client == ForBranch)
        return family == OfTest ? Air_BranchTest8 : Air_Branch8;
    if (width < Width32)
        return Air_Oops;
    switch (g->client) {
    case ForBranch:
        return family == OfTest ? (is64 ? Air_BranchTest64 : Air_BranchTest32) : is64 ? Air_Branch64 : Air_Branch32;
    case ForCompare:
        return family == OfTest ? (is64 ? Air_Test64 : Air_Test32) : is64 ? Air_Compare64 : Air_Compare32;
    case ForSelect:
        if (isInt)
            return family == OfTest ? (is64 ? Air_MoveConditionallyTest64 : Air_MoveConditionallyTest32) : is64 ? Air_MoveConditionally64 : Air_MoveConditionally32;
        return family == OfTest ? (is64 ? Air_MoveDoubleConditionallyTest64 : Air_MoveDoubleConditionallyTest32) : is64 ? Air_MoveDoubleConditionally64 : Air_MoveDoubleConditionally32;
    }
    return Air_Oops;
}

/// The condition, one or two operands, and behind them what the client adds. `right` is NULL for a comparison with zero.
static bool tryInst(const GenericCompare *g, AirOpcode opcode, AirArg condition, const B3ArgPromise *left, const B3ArgPromise *right, AirInst *result)
{
    B3LowerToAir *l = g->l;
    if (opcode == Air_Oops)
        return false;
    uint8_t kinds[6] = { condition.kind, B3ArgPromise_kind(left) };
    AirArg args[6] = { condition };
    uint32_t count = 2, more = 0;
    if (right)
        kinds[count++] = B3ArgPromise_kind(right);
    AirArg rest[3];
    switch (g->client) {
    case ForBranch:
        if (!Air_isValidFormStatic(opcode, count, kinds))
            return false;
        break;
    case ForCompare:
        kinds[count] = AirArg_Tmp;
        if (!Air_isValidFormStatic(opcode, count + 1, kinds))
            return false;
        break;
    case ForSelect: {
        B3Value *thenValue = l->value->child[1], *elseValue = l->value->child[2];
        kinds[count] = AirArg_Tmp, kinds[count + 1] = AirArg_ZeroReg, kinds[count + 2] = AirArg_Tmp;
        if (right && B3Value_isInt(elseValue, 0) && Air_isValidFormStatic(opcode, count + 3, kinds)) {
            rest[2] = tmp(l->value);
            rest[0] = tmp(thenValue);
            rest[1] = AirArg_zeroReg();
            more = 3;
            break;
        }
        kinds[count + 1] = AirArg_Tmp;
        if (Air_isValidFormStatic(opcode, count + 3, kinds)) {
            rest[2] = tmp(l->value);
            rest[0] = tmp(thenValue);
            rest[1] = tmp(elseValue);
            more = 3;
            break;
        }
        if (!Air_isValidFormStatic(opcode, count + 2, kinds))
            return false;
        rest[1] = tmp(l->value);
        rest[0] = tmp(thenValue);
        append(Air_relaxedMoveForType(l->value->type), tmp(elseValue), rest[1]);
        more = 2;
        break;
    }
    }
    args[1] = B3ArgPromise_consume(l, left);
    if (right)
        args[2] = B3ArgPromise_consume(l, right);
    if (g->client == ForCompare)
        rest[more++] = tmp(l->value);
    for (uint32_t i = 0; i < more; i++)
        args[count + i] = rest[i];
    AirInst inst = B3ArgPromise_inst(left, AirInst_make(l->code, opcode, l->value, count + more, args));
    *result = right ? B3ArgPromise_inst(right, inst) : inst;
    return true;
}

static B3ArgPromise loadPromise(const GenericCompare *g, B3Value *load, B3Opcode opcode) { return B3LowerToAir_loadPromise(g->l, load, opcode, AddrRequestMode_NoRestriction); }
static B3ArgPromise promiseOfArg(AirArg arg) { return (B3ArgPromise){ .arg = arg }; }

typedef enum FusionResult { CannotFuse, FuseAndCommit, Fuse } FusionResult;
/// Asks whether a value that is no load may be computed here, and notes when it is shared. Whoever then fuses it calls commitFusion().
static FusionResult prepareToFuse(GenericCompare *g, B3Value *value)
{
    B3LowerToAir *l = g->l;
    if (value == l->value)
        return Fuse;
    if (g->canCommitInternal && canBeInternal(value))
        return FuseAndCommit;
    for (uint32_t i = 0; i < B3Value_numChildren(value); i++) {
        if (isLocked(B3Value_children(value)[i]))
            return CannotFuse;
    }
    g->canCommitInternal = false;
    return Fuse;
}
static void commitFusion(GenericCompare *g, B3Value *value, FusionResult result)
{
    if (result == FuseAndCommit)
        B3LowerToAir_commitInternal(g->l, value);
}

static bool tryCompare(GenericCompare *g, Width width, RelationalCondition condition, B3ArgPromise left, B3ArgPromise right, AirInst *result)
{
    AirOpcode opcode = opcodeFor(g, OfRelation, width);
    return tryInst(g, opcode, AirArg_relCond(condition), &left, &right, result) || tryInst(g, opcode, AirArg_relCond(commute(condition)), &right, &left, result);
}
static bool tryCompareLoadImm(GenericCompare *g, Width width, RelationalCondition condition, B3Opcode loadOpcode, Signedness signedness, AirInst *result)
{
    B3Value *left = g->value->child[0], *right = g->value->child[1];
    if (!isImm(right) || !isRepresentableAs(width, signedness, B3Value_asInt(right)))
        return false;
    if (!tryCompare(g, width, condition, loadPromise(g, left, loadOpcode), promiseOfArg(imm(right)), result))
        return false;
    B3LowerToAir_commitInternal(g->l, left);
    return true;
}

static bool createRelCond(GenericCompare *g, RelationalCondition relational, DoubleCondition ofDoubles, AirInst *result)
{
    B3LowerToAir *l = g->l;
    B3Value *left = g->value->child[0], *right = g->value->child[1];
    if (g->inverted)
        relational = invert(relational), ofDoubles = invertDouble(ofDoubles);
    B3ArgPromise leftTmp = B3ArgPromise_tmp(left), rightTmp = B3ArgPromise_tmp(right);
    if (B3Type_isInt(left->type)) {
        Width width = B3Type_width(left->type);
        if (g->canCommitInternal) {
            if (isSignedCond(relational) && tryCompareLoadImm(g, Width8, relational, B3_Load8S, IsSigned, result))
                return true;
            if (isUnsignedCond(relational) && tryCompareLoadImm(g, Width8, relational, B3_Load8Z, IsUnsigned, result))
                return true;
            if (isSignedCond(relational) && tryCompareLoadImm(g, Width16, relational, B3_Load16S, IsSigned, result))
                return true;
            if (isUnsignedCond(relational) && tryCompareLoadImm(g, Width16, relational, B3_Load16Z, IsUnsigned, result))
                return true;
            if (tryCompareLoadImm(g, width, relational, B3_Load, IsSigned, result))
                return true;
            if (tryCompare(g, width, relational, loadPromise(g, left, B3_Load), rightTmp, result)) {
                commitInternal(left);
                return true;
            }
            if (tryCompare(g, width, relational, leftTmp, loadPromise(g, right, B3_Load), result)) {
                commitInternal(right);
                return true;
            }
        }
        if (isImm(right) && isRepresentableAs(Width32, IsSigned, B3Value_asInt(right)) && tryCompare(g, width, relational, leftTmp, promiseOfArg(imm(right)), result))
            return true;
        return tryInst(g, opcodeFor(g, OfRelation, width), AirArg_relCond(relational), &leftTmp, &rightTmp, result);
    }
    bool isFloat = left->type == B3_Float;
    AirArg condition = AirArg_doubleCond(ofDoubles);
    bool isZero = isFloat ? isOpcode(right, B3_ConstFloat) && !((B3ConstValue *)right)->i32 : isOpcode(right, B3_ConstDouble) && !((B3ConstValue *)right)->i64;
    if (isZero && tryInst(g, opcodeFor(g, isFloat ? OfFloatWithZero : OfDoubleWithZero, Width64), condition, &leftTmp, NULL, result)) {
        if (canBeInternal(right))
            commitInternal(right);
        return true;
    }
    return tryInst(g, opcodeFor(g, isFloat ? OfFloat : OfDouble, Width64), condition, &leftTmp, &rightTmp, result);
}

static AirArg testCondition(const GenericCompare *g) { return AirArg_resCond(g->inverted ? Zero : NonZero); }
static bool tryTest(GenericCompare *g, Width width, B3ArgPromise left, B3ArgPromise right, AirInst *result)
{
    AirOpcode opcode = opcodeFor(g, OfTest, width);
    return tryInst(g, opcode, testCondition(g), &left, &right, result) || tryInst(g, opcode, testCondition(g), &right, &left, result);
}
/// A load that extends the sign makes high bits, so a number that has some cannot be asked of the narrow place.
static bool tryTestLoadImm(GenericCompare *g, Width width, Signedness signedness, B3Opcode loadOpcode, AirInst *result)
{
    B3Value *left = g->value->child[0], *right = g->value->child[1];
    if (!B3Value_hasInt(right) || (signedness == IsSigned && !isRepresentableAs(width, IsUnsigned, B3Value_asInt(right))))
        return false;
    AirArg numbers[] = { B3LowerToAir_bitImm(right), B3LowerToAir_bitImm64(right) };
    for (uint32_t i = 0; i < 2; i++) {
        if (AirArg_isSet(&numbers[i]) && tryTest(g, width, loadPromise(g, left, loadOpcode), promiseOfArg(numbers[i]), result)) {
            B3LowerToAir_commitInternal(g->l, left);
            return true;
        }
    }
    return false;
}

static bool createTestOfBitAnd(GenericCompare *g, AirInst *result)
{
    B3LowerToAir *l = g->l;
    B3Value *left = g->value->child[0], *right = g->value->child[1];
    Width width = B3Type_width(g->value->type);
    B3ArgPromise leftTmp = B3ArgPromise_tmp(left), rightTmp = B3ArgPromise_tmp(right);
    if (g->canCommitInternal) {
        if (tryTestLoadImm(g, Width8, IsUnsigned, B3_Load8Z, result) || tryTestLoadImm(g, Width8, IsSigned, B3_Load8S, result) || tryTestLoadImm(g, Width16, IsUnsigned, B3_Load16Z, result)
            || tryTestLoadImm(g, Width16, IsSigned, B3_Load16S, result) || tryTestLoadImm(g, Width32, IsSigned, B3_Load, result) || tryTestLoadImm(g, width, IsUnsigned, B3_Load, result))
            return true;
        if (tryTest(g, width, loadPromise(g, left, B3_Load), rightTmp, result)) {
            commitInternal(left);
            return true;
        }
        if (tryTest(g, width, leftTmp, loadPromise(g, right, B3_Load), result)) {
            commitInternal(right);
            return true;
        }
    }
    if (B3Value_hasInt(right)) {
        int64_t number = B3Value_asInt(right);
        B3ArgPromise rightImm = promiseOfArg(B3LowerToAir_bitImm(right)), rightImm64 = promiseOfArg(B3LowerToAir_bitImm64(right));
        if (((width == Width32 && number == 0xffffffff) || (width == Width64 && number == -1)) && tryTest(g, width, leftTmp, leftTmp, result))
            return true;
        if (isRepresentableAs(Width32, IsUnsigned, number) && (tryTest(g, Width32, leftTmp, rightImm, result) || tryTest(g, Width32, leftTmp, rightImm64, result)))
            return true;
        if (tryTest(g, width, leftTmp, rightImm, result) || tryTest(g, width, leftTmp, rightImm64, result))
            return true;
    }
    return tryTest(g, width, leftTmp, rightTmp, result);
}

static bool attemptFused(GenericCompare *g, AirInst *result)
{
    B3Opcode opcode = g->value->kind.opcode;
    switch ((int)opcode) {
    case B3_NotEqual: return createRelCond(g, NotEqual, DoubleNotEqualOrUnordered, result);
    case B3_Equal: return createRelCond(g, Equal, DoubleEqualAndOrdered, result);
    case B3_LessThan: return createRelCond(g, LessThan, DoubleLessThanAndOrdered, result);
    case B3_GreaterThan: return createRelCond(g, GreaterThan, DoubleGreaterThanAndOrdered, result);
    case B3_LessEqual: return createRelCond(g, LessThanOrEqual, DoubleLessThanOrEqualAndOrdered, result);
    case B3_GreaterEqual: return createRelCond(g, GreaterThanOrEqual, DoubleGreaterThanOrEqualAndOrdered, result);
    case B3_EqualOrUnordered: return createRelCond(g, Equal, DoubleEqualOrUnordered, result);
    case B3_Above: return createRelCond(g, Above, DoubleEqualAndOrdered, result);
    case B3_Below: return createRelCond(g, Below, DoubleEqualAndOrdered, result);
    case B3_AboveEqual: return createRelCond(g, AboveOrEqual, DoubleEqualAndOrdered, result);
    case B3_BelowEqual: return createRelCond(g, BelowOrEqual, DoubleEqualAndOrdered, result);
    case B3_BitAnd: return createTestOfBitAnd(g, result);
    }
    return false;
}

static bool isInversion(const B3Value *value)
{
    return (isOpcode(value, B3_BitXor) && B3Value_isInt(value->child[1], 1) && B3Value_returnsBool(value->child[0])) || (isOpcode(value, B3_Equal) && B3Value_isInt(value->child[1], 0));
}

/// The instruction that asks `value`, not yet appended: a comparison, a test of bits, or a test of the whole value against zero.
static AirInst createGenericCompare(B3LowerToAir *l, CompareClient client, B3Value *value)
{
    GenericCompare compare = { l, client, value, true, false }, *g = &compare;
    AirInst result;
    while (isInversion(g->value)) {
        FusionResult fusion = prepareToFuse(g, g->value);
        if (fusion == CannotFuse)
            break;
        commitFusion(g, g->value, fusion);
        g->value = g->value->child[0];
        g->inverted = !g->inverted;
    }
    value = g->value;
    Width width = B3Type_width(value->type);
    FusionResult fusion = prepareToFuse(g, value);
    if (fusion != CannotFuse && attemptFused(g, &result)) {
        commitFusion(g, value, fusion);
        return result;
    }
    B3ArgPromise valueTmp = B3ArgPromise_tmp(value);
    if (AirArg_isValidBitImmForm(-1)) {
        B3ArgPromise all = promiseOfArg(AirArg_bitImm(-1));
        if (g->canCommitInternal && B3Opcode_isMemory(value->kind.opcode)) {
            static const struct { uint8_t width, opcode; } narrow[] = { { Width8, B3_Load8Z }, { Width8, B3_Load8S }, { Width16, B3_Load16Z }, { Width16, B3_Load16S } };
            for (uint32_t i = 0; i < 5; i++) {
                if (tryTest(g, i < 4 ? (Width)narrow[i].width : width, loadPromise(g, value, i < 4 ? (B3Opcode)narrow[i].opcode : B3_Load), all, &result)) {
                    commitInternal(value);
                    return result;
                }
            }
        }
        if (tryInst(g, opcodeFor(g, OfTest, width), testCondition(g), &valueTmp, &all, &result))
            return result;
    }
    if (!tryInst(g, opcodeFor(g, OfTest, width), testCondition(g), &valueTmp, &valueTmp, &result))
        B3LowerToAir_stop(l, "no form of a test");
    return result;
}

/// Chains of comparisons on arm64: `a == b && c < d` becomes cmp and ccmp and one branch on the flags.
enum { maxCompareChainSize = 4 };
typedef enum CompareChainType { ChainAnd, ChainOr, ChainCompare } CompareChainType;
typedef struct CompareChainNode {
    B3Value *value;
    uint8_t type;
    /// For And and Or only: turned round when its condition is set. A comparison is turned round at once.
    bool requiresNegation;
    RelationalCondition relCond;
    struct CompareChainNode *left, *right;
} CompareChainNode;
typedef struct CompareChain {
    Vector(CompareChainNode *) logicalNodes;
    Vector(B3Value *) usedValues;
} CompareChain;

static void CompareChainNode_setCondition(CompareChainNode *node, RelationalCondition condition)
{
    node->relCond = node->requiresNegation ? invert(condition) : condition;
    node->requiresNegation = false;
}
static void CompareChainNode_markRequiresNegation(CompareChainNode *node)
{
    if (node->type == ChainCompare)
        node->relCond = invert(node->relCond), node->requiresNegation = false;
    else
        node->requiresNegation = !node->requiresNegation;
}

/// The ten that both kinds of numbers could have; EqualOrUnordered needs two flags.
static bool isComparisonOpcode(B3Opcode o) { return o >= B3_Equal && o <= B3_BelowEqual; }
static RelationalCondition relationalConditionForOpcode(B3Opcode opcode)
{
    static const uint8_t conditions[] = {
        [B3_Equal] = Equal, [B3_NotEqual] = NotEqual, [B3_LessThan] = LessThan, [B3_GreaterThan] = GreaterThan, [B3_LessEqual] = LessThanOrEqual, [B3_GreaterEqual] = GreaterThanOrEqual,
        [B3_Above] = Above, [B3_Below] = Below, [B3_AboveEqual] = AboveOrEqual, [B3_BelowEqual] = BelowOrEqual,
    };
    return (RelationalCondition)conditions[opcode];
}
/// fcmp leaves C and V behind for numbers without an order, so "less" has to ask as unsigned numbers do.
static RelationalCondition floatRelationalConditionForOpcode(B3Opcode opcode)
{
    return opcode == B3_LessThan ? Below : opcode == B3_LessEqual ? BelowOrEqual : relationalConditionForOpcode(opcode);
}
static AirOpcode compareOnFlagsOpcodeForType(B3Type type)
{
    return type == B3_Float ? Air_CompareOnFlagsFloat : type == B3_Double ? Air_CompareOnFlagsDouble : type == B3_Int64 ? Air_CompareOnFlags64 : Air_CompareOnFlags32;
}
static AirOpcode compareConditionallyOnFlagsOpcodeForType(B3Type type)
{
    return type == B3_Float ? Air_CompareConditionallyOnFlagsFloat : type == B3_Double ? Air_CompareConditionallyOnFlagsDouble
        : type == B3_Int64 ? Air_CompareConditionallyOnFlags64 : Air_CompareConditionallyOnFlags32;
}
/// ccmp and ccmn have five bits for a number.
static bool isValidConditionalCompareImmediate(int64_t value) { return -31 <= value && value <= 31; }
static bool isConditionalCompareImmediate(const B3Value *v) { return B3Value_hasInt(v) && isValidConditionalCompareImmediate(B3Value_asInt(v)); }
/// The fewest flags of N 8, Z 4, C 2, V 1 that make the condition true.
static uint32_t nzcvForCondition(RelationalCondition condition)
{
    static const uint8_t flags[] = { [Equal] = 4, [LessThan] = 8, [LessThanOrEqual] = 4, [Above] = 2, [AboveOrEqual] = 2, [GreaterThan] = 0, [GreaterThanOrEqual] = 0, [NotEqual] = 0, [Below] = 0,
        [BelowOrEqual] = 0 };
    return flags[condition];
}

static CompareChainNode *findCompareChain(B3LowerToAir *l, CompareChain *chain, B3Value *value);
static CompareChainNode *findNegatedChain(B3LowerToAir *l, CompareChain *chain, B3Value *value)
{
    CompareChainNode *negated = findCompareChain(l, chain, value->child[0]);
    if (!negated)
        return NULL;
    CompareChainNode_markRequiresNegation(negated);
    Vector_append(l->arena, &chain->usedValues, value);
    return negated;
}
static CompareChainNode *findCompareChainOrNothing(B3LowerToAir *l, CompareChain *chain, B3Value *value)
{
    B3Opcode opcode = value->kind.opcode;
    if (isComparisonOpcode(opcode)) {
        B3Type type = value->child[0]->type;
        bool isFloat = B3Type_isFloat(type);
        if ((!B3Type_isInt(type) && !isFloat) || (isFloat && opcode >= B3_Above) || !canBeInternal(value))
            return NULL;
        if (opcode == B3_Equal && B3Value_isInt(value->child[1], 0)) {
            CompareChainNode *negated = findNegatedChain(l, chain, value);
            if (negated)
                return negated;
        }
        CompareChainNode *node = Arena_allocate(l->arena, sizeof *node);
        *node = (CompareChainNode){ .value = value, .type = ChainCompare, .relCond = isFloat ? floatRelationalConditionForOpcode(opcode) : relationalConditionForOpcode(opcode) };
        Vector_append(l->arena, &chain->usedValues, value);
        return node;
    }
    if (opcode == B3_BitXor) {
        if (!B3Type_isInt(value->child[0]->type) || !canBeInternal(value))
            return NULL;
        return value->type != B3_Int32 && B3Value_isInt(value->child[1], 1) ? findNegatedChain(l, chain, value) : NULL;
    }
    if ((opcode != B3_BitAnd && opcode != B3_BitOr) || value->type != B3_Int32 || !canBeInternal(value))
        return NULL;
    CompareChainNode *left = findCompareChain(l, chain, value->child[0]);
    CompareChainNode *right = left ? findCompareChain(l, chain, value->child[1]) : NULL;
    if (!right || (left->type != ChainCompare && right->type != ChainCompare))
        return NULL;
    bool swaps = left->type == ChainCompare && right->type != ChainCompare;
    CompareChainNode *node = Arena_allocate(l->arena, sizeof *node);
    *node = (CompareChainNode){ .value = value, .type = opcode == B3_BitAnd ? ChainAnd : ChainOr, .relCond = Equal, .left = swaps ? right : left, .right = swaps ? left : right };
    Vector_append(l->arena, &chain->logicalNodes, node);
    Vector_append(l->arena, &chain->usedValues, value);
    return node;
}
/// NULL: no chain, and nothing is noted.
static CompareChainNode *findCompareChain(B3LowerToAir *l, CompareChain *chain, B3Value *value)
{
    uint32_t savedLogicalSize = chain->logicalNodes.size, savedUsedSize = chain->usedValues.size;
    CompareChainNode *node = findCompareChainOrNothing(l, chain, value);
    if (!node)
        chain->logicalNodes.size = savedLogicalSize, chain->usedValues.size = savedUsedSize;
    return node;
}

typedef struct ConditionalCompare { RelationalCondition ccmpCondition, defaultFlags; B3Value *left, *right; AirOpcode opcode; } ConditionalCompare;
/// `*first` becomes the comparison that begins; the others are written in order, one for each logical node.
static void buildCompareSequence(const CompareChain *chain, B3Value **first, ConditionalCompare *compares)
{
    Vector_for(&chain->logicalNodes, i) {
        CompareChainNode *node = chain->logicalNodes.data[i], *lhs = node->left, *rhs = node->right;
        bool isOr = node->type == ChainOr;
        if (!i) {
            const B3Value *lhsRight = lhs->value->child[1], *rhsRight = rhs->value->child[1];
            bool rhsRightCanBeImmediate = isConditionalCompareImmediate(rhsRight);
            if (!rhsRightCanBeImmediate && (isConditionalCompareImmediate(lhsRight) || isImm(rhsRight))) {
                CompareChainNode *other = lhs;
                lhs = rhs, rhs = other;
            }
            *first = lhs->value;
        }
        RelationalCondition lhsCondition = lhs->relCond, rhsCondition = rhs->relCond, ccmpCondition = isOr ? invert(lhsCondition) : lhsCondition,
                            defaultFlags = isOr ? rhsCondition : invert(rhsCondition);
        B3Value *left = rhs->value->child[0], *right = rhs->value->child[1];
        if (isConditionalCompareImmediate(left)) {
            rhsCondition = commute(rhsCondition), defaultFlags = commute(defaultFlags);
            left = right, right = rhs->value->child[0];
        }
        compares[i] = (ConditionalCompare){ ccmpCondition, defaultFlags, left, right, compareConditionallyOnFlagsOpcodeForType(left->type) };
        CompareChainNode_setCondition(node, rhsCondition);
    }
}

static bool tryEmitConditionalCompareChain(B3LowerToAir *l, B3Value *condition)
{
    if ((!isOpcode(condition, B3_BitAnd) && !isOpcode(condition, B3_BitOr)) || !canBeInternal(condition))
        return false;
    CompareChain chain = { 0 };
    if (!findCompareChain(l, &chain, condition) || chain.logicalNodes.size > maxCompareChainSize)
        return false;
    const CompareChainNode *firstNode = chain.logicalNodes.data[0];
    if (firstNode->left->type != ChainCompare || firstNode->right->type != ChainCompare)
        return false;
    Vector_for(&chain.usedValues, i)
        commitInternal(chain.usedValues.data[i]);

    B3Value *first;
    ConditionalCompare compares[maxCompareChainSize];
    buildCompareSequence(&chain, &first, compares);
    B3Value *firstLeft = first->child[0], *firstRight = first->child[1];
    AirOpcode compareOpcode = compareOnFlagsOpcodeForType(firstLeft->type);
    AirArg left = tmp(firstLeft);
    append(compareOpcode, left, isImm(firstRight) && isValidForm(compareOpcode, AirArg_Tmp, AirArg_Imm) ? imm(firstRight) : tmp(firstRight));
    for (uint32_t i = 0; i < chain.logicalNodes.size; i++) {
        const ConditionalCompare *compare = &compares[i];
        bool isNumber = isConditionalCompareImmediate(compare->right) && isValidForm(compare->opcode, AirArg_Tmp, AirArg_Imm, AirArg_Imm, AirArg_RelCond);
        left = tmp(compare->left);
        AirArg right = isNumber ? imm(compare->right) : tmp(compare->right);
        append(compare->opcode, left, right, immForInt(nzcvForCondition(compare->defaultFlags)), AirArg_relCond(compare->ccmpCondition));
    }
    append(Air_BranchOnFlags, AirArg_relCond(Vector_last(&chain.logicalNodes)->relCond));
    return true;
}

/// A tree of BitOr over BitXor is zero when both sides of every BitXor are equal.
enum { maxXorOrLeaves = maxCompareChainSize + 1, maxXorOrNodes = 3 * maxXorOrLeaves };
typedef struct XorOrChain { uint32_t numLeaves, numInternals; B3Value *leaves[maxXorOrLeaves], *internals[maxXorOrNodes]; } XorOrChain;
static bool collectXorOrChain(const B3LowerToAir *l, XorOrChain *chain, B3Value *value)
{
    if (chain->numInternals >= maxXorOrNodes || !B3Type_isInt(value->type) || !canBeInternal(value))
        return false;
    chain->internals[chain->numInternals++] = value;
    switch ((int)value->kind.opcode) {
    case B3_BitXor:
        if (chain->numLeaves > maxCompareChainSize)
            return false;
        chain->leaves[chain->numLeaves++] = value;
        return true;
    case B3_ZExt32:
        return collectXorOrChain(l, chain, value->child[0]);
    case B3_BitOr:
        return collectXorOrChain(l, chain, value->child[0]) && collectXorOrChain(l, chain, value->child[1]);
    }
    return false;
}
/// A number stands on the right.
static B3Value *leafRight(const B3Value *leaf) { return B3Value_hasInt(leaf->child[0]) && !B3Value_hasInt(leaf->child[1]) ? leaf->child[0] : leaf->child[1]; }
static B3Value *leafLeft(const B3Value *leaf) { return leafRight(leaf) == leaf->child[1] ? leaf->child[0] : leaf->child[1]; }
static AirArg compareImmediate(const XorOrChain *chain, uint32_t index)
{
    const B3Value *leaf = chain->leaves[index], *right = leafRight(leaf);
    bool fits = index ? isConditionalCompareImmediate(right) && isValidForm(compareConditionallyOnFlagsOpcodeForType(leaf->type), AirArg_Tmp, AirArg_Imm, AirArg_Imm, AirArg_RelCond)
        : isImm(right) && isValidForm(compareOnFlagsOpcodeForType(leaf->type), AirArg_Tmp, AirArg_Imm);
    return fits ? imm(right) : (AirArg){ 0 };
}
/// What eor would have taken as a mask of bits, and cmp needs in a register: the instructions that this costs.
static uint32_t extraMaterializations(const B3Value *leaf)
{
    int64_t number = B3Value_asInt(leafRight(leaf));
    bool is32 = leaf->type == B3_Int32;
    if (!(is32 ? AirArg_isValidBitImmForm(number) : AirArg_isValidBitImm64Form(number)))
        return 0;
    uint32_t halfwords = is32 ? 2 : 4, zeros = 0, ones = 0;
    for (uint32_t i = 0; i < halfwords; i++) {
        uint16_t halfword = (uint16_t)((uint64_t)number >> (16 * i));
        zeros += !halfword, ones += halfword == 0xffff;
    }
    uint32_t moves = halfwords - (zeros > ones ? zeros : ones);
    return moves ? moves : 1;
}

/// Afterwards the flags say Equal if the value is zero, else NotEqual.
static bool tryAppendXorOrChainCompare(B3LowerToAir *l, B3Value *value)
{
    XorOrChain chain = { 0 };
    if (!isOpcode(value, B3_BitOr) || !collectXorOrChain(l, &chain, value))
        return false;
    B3Value **leaves = chain.leaves;
    for (uint32_t i = 0; i < chain.numLeaves; i++) {
        const B3Value *right = leafRight(leaves[i]);
        if (isImm(right) && !isConditionalCompareImmediate(right)) {
            B3Value *leaf = leaves[i];
            leaves[i] = leaves[0], leaves[0] = leaf;
            break;
        }
    }
    uint32_t extra = 0;
    for (uint32_t i = 0; i < chain.numLeaves; i++) {
        AirArg number = compareImmediate(&chain, i);
        if (B3Value_hasInt(leafRight(leaves[i])) && !AirArg_isSet(&number))
            extra += extraMaterializations(leaves[i]);
    }
    if (extra >= chain.numLeaves)
        return false;
    for (uint32_t i = 0; i < chain.numInternals; i++)
        commitInternal(chain.internals[i]);
    for (uint32_t i = 0; i < chain.numLeaves; i++) {
        AirArg left = tmp(leafLeft(leaves[i])), right = compareImmediate(&chain, i);
        if (!AirArg_isSet(&right))
            right = tmp(leafRight(leaves[i]));
        if (i)
            append(compareConditionallyOnFlagsOpcodeForType(leaves[i]->type), left, right, immForInt(nzcvForCondition(NotEqual)), AirArg_relCond(Equal));
        else
            append(compareOnFlagsOpcodeForType(leaves[i]->type), left, right);
    }
    return true;
}
static bool tryEmitXorOrChainBranch(B3LowerToAir *l, B3Value *condition)
{
    B3Value *comparison = NULL;
    bool isEqual = isOpcode(condition, B3_Equal);
    if ((isEqual || isOpcode(condition, B3_NotEqual)) && B3Value_isInt(condition->child[1], 0)) {
        comparison = condition;
        condition = condition->child[0];
    }
    if (!tryAppendXorOrChainCompare(l, condition))
        return false;
    commitInternal(comparison);
    append(Air_BranchOnFlags, AirArg_relCond(isEqual ? Equal : NotEqual));
    return true;
}

/// Equal and NotEqual of a CAS and what it expected: whether it has stored.
static bool isCASResult(const B3LowerToAir *l, const B3Value *comparison)
{
    const B3Value *cas = comparison->child[0];
    return isOpcode(cas, B3_AtomicStrongCAS) && ((const B3MemoryValue *)cas)->accessWidth >= Width32 && cas->child[0] == comparison->child[1] && canBeInternal(cas) && !crossesInterference(cas);
}

void B3LowerToAir_lowerComparison(B3LowerToAir *l)
{
    B3Value *value = l->value, *left = value->child[0];
    if (isOpcode(value, B3_Equal) || isOpcode(value, B3_NotEqual)) {
        if (isCASResult(l, value)) {
            commitInternal(left);
            B3LowerToAir_appendCAS(l, left, isOpcode(value, B3_NotEqual));
            return;
        }
        if (B3LowerToAir_isARM64 && B3Value_isInt(value->child[1], 0) && tryAppendXorOrChainCompare(l, left)) {
            append(Air_SetOnFlags, AirArg_relCond(isOpcode(value, B3_Equal) ? Equal : NotEqual), tmp(value));
            return;
        }
    }
    B3LowerToAir_appendInst(l, createGenericCompare(l, ForCompare, value));
}

void B3LowerToAir_lowerSelect(B3LowerToAir *l)
{
    if (l->value->type == B3_V128)
        B3LowerToAir_stop(l, "vectors are not written yet");
    B3LowerToAir_appendInst(l, createGenericCompare(l, ForSelect, l->value->child[0]));
}

static void appendCheck(B3LowerToAir *l, AirSpecial *special, uint32_t count, const AirArg *branchArgs, uint32_t numSkipped)
{
    B3AirArgs args = { 0 };
    Vector_append(l->arena, &args, AirArg_special(special));
    for (uint32_t i = 0; i < count; i++)
        Vector_append(l->arena, &args, branchArgs[i]);
    B3LowerToAir_fillStackmap(l, &args, (B3StackmapValue *)l->value, numSkipped);
    B3LowerToAir_appendPatch(l, Air_Patch, l->value, &args);
}

void B3LowerToAir_lowerCheck(B3LowerToAir *l)
{
    AirInst branch = createGenericCompare(l, ForBranch, B3Value_children(l->value)[0]);
    appendCheck(l, AirCode_checkSpecialForBranch(l->code, &branch), branch.numArgs, AirInst_args(&branch), 1);
}

/// Loads are not fused here: an address in a stackmap is one of the stack.
void B3LowerToAir_lowerCheckMath(B3LowerToAir *l)
{
    B3Value *value = l->value, *left = B3Value_children(value)[0], *right = B3Value_children(value)[1];
    bool is32 = value->type == B3_Int32;
    AirArg result = tmp(value), args[5] = { AirArg_resCond(Overflow) };
    uint32_t count = 1;
    if (isOpcode(value, B3_CheckSub) && B3Value_isInt(left, 0)) {
        append(Air_Move, tmp(right), result);
        args[count++] = result;
        appendCheck(l, AirCode_checkSpecial(l->code, is32 ? Air_BranchNeg32 : Air_BranchNeg64, false, count, RoleMode_SameAsRep), count, args, 2);
        return;
    }
    AirOpcode opcode = is32 ? Air_BranchSub32 : Air_BranchSub64;
    B3StackmapSpecialRoleMode role = RoleMode_SameAsRep;
    if (isOpcode(value, B3_CheckAdd))
        opcode = is32 ? Air_BranchAdd32 : Air_BranchAdd64, role = RoleMode_ForceLateUseUnlessRecoverable;
    else if (isOpcode(value, B3_CheckMul))
        opcode = is32 ? Air_BranchMul32 : Air_BranchMul64, role = RoleMode_ForceLateUse;
    if (isImm(right) && isValidForm(opcode, AirArg_ResCond, AirArg_Tmp, AirArg_Imm, AirArg_Tmp)) {
        args[count++] = tmp(left);
        args[count++] = imm(right);
    } else if (isImm(right) && isValidForm(opcode, AirArg_ResCond, AirArg_Imm, AirArg_Tmp)) {
        args[count++] = imm(right);
        append(Air_Move, tmp(left), result);
    } else if (isValidForm(opcode, AirArg_ResCond, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp)) {
        args[count++] = tmp(left);
        args[count++] = tmp(right);
    } else if (isValidForm(opcode, AirArg_ResCond, AirArg_Tmp, AirArg_Tmp)) {
        bool movesRight = isOpcode(value, B3_CheckAdd) && B3LowerToAir_preferRightForResult(l, left, right);
        args[count++] = tmp(movesRight ? left : right);
        append(Air_Move, tmp(movesRight ? right : left), result);
    } else if (isValidForm(opcode, AirArg_ResCond, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp)) {
        args[count++] = tmp(left);
        args[count++] = tmp(right);
        args[count++] = newGPTmp();
    }
    args[count++] = result;
    appendCheck(l, AirCode_checkSpecial(l->code, opcode, false, count, role), count, args, 2);
}

static bool isAllOnes(const B3Value *v) { return isOpcode(v, B3_BitXor) && B3Value_isInt(v->child[1], -1); }
static bool isRightShift(const B3Value *v) { return isOpcode(v, B3_SShr) || isOpcode(v, B3_ZShr); }
/// `(value >> n) & 1`, `value & (1 << n)` and both with the value turned round: one instruction that asks for a bit.
static bool tryAppendBranchTestBit(B3LowerToAir *l, B3Value *predicate)
{
    B3Value *andValue = predicate->child[0], *andMask = predicate->child[1], *testValue = NULL, *bitOffset = NULL, *internalNode = NULL, *negationNode = NULL;
    AirOpcode opcode = andValue->type == B3_Int32 ? Air_BranchTestBit32 : Air_BranchTestBit64;
    bool inverted = false;
    if (B3Value_isInt(andMask, 1) && isAllOnes(andValue) && isRightShift(andValue->child[0])) {
        negationNode = andValue;
        internalNode = andValue->child[0];
        testValue = internalNode->child[0], bitOffset = internalNode->child[1];
        inverted = true;
    }
    if (B3Value_isInt(andMask, 1) && isRightShift(andValue)) {
        internalNode = andValue;
        testValue = andValue->child[0], bitOffset = andValue->child[1];
    }
    if (isOpcode(andMask, B3_Shl) && B3Value_isInt(andMask->child[0], 1)) {
        internalNode = andMask;
        testValue = andValue, bitOffset = andMask->child[1];
    }
    if (!negationNode && testValue && isAllOnes(testValue)) {
        negationNode = testValue;
        testValue = testValue->child[0];
        inverted = !inverted;
    }
    if (!testValue || !bitOffset)
        return false;
    B3ArgPromise promises[] = { B3LowerToAir_loadPromise(l, testValue, B3_Load, AddrRequestMode_NoRestriction), B3ArgPromise_tmp(testValue) };
    for (uint32_t i = 0; i < 2; i++) {
        uint8_t kind = B3ArgPromise_kind(&promises[i]);
        bool hasLoad = kind != AirArg_Tmp;
        if (!B3ArgPromise_isSet(&promises[i]) || !(hasLoad ? canBeInternal(testValue) : !isLocked(testValue)) || (negationNode && !canBeInternal(negationNode)) || !canBeInternal(internalNode))
            continue;
        bool isNumber = B3Value_hasInt(bitOffset) && isValidForm(opcode, AirArg_ResCond, kind, AirArg_Imm);
        if (!isNumber && (isLocked(bitOffset) || !isValidForm(opcode, AirArg_ResCond, kind, AirArg_Tmp)))
            continue;
        commitInternal(predicate);
        commitInternal(internalNode);
        if (hasLoad)
            commitInternal(testValue);
        commitInternal(negationNode);
        AirArg base = B3ArgPromise_consume(l, &promises[i]), bit = isNumber ? AirArg_imm(B3Value_asInt(bitOffset)) : tmp(bitOffset);
        B3LowerToAir_appendInst(l, B3ArgPromise_inst(&promises[i], AirInst_of(l->code, opcode, l->value, AirArg_resCond(inverted ? Zero : NonZero), base, bit)));
        return true;
    }
    return false;
}

/// A branch on what a CAS says.
static bool tryAppendBranchOnCAS(B3LowerToAir *l, B3Value *predicate)
{
    B3Value *cas = predicate;
    bool invertsResult = false;
    if (isOpcode(predicate, B3_AtomicStrongCAS)) {
        if (!B3Value_isInt(predicate->child[0], 0) || ((B3MemoryValue *)predicate)->accessWidth < Width32 || crossesInterference(predicate))
            return false;
        invertsResult = true;
    } else if (isOpcode(predicate, B3_Equal) || isOpcode(predicate, B3_NotEqual)) {
        if (!isCASResult(l, predicate))
            return false;
        cas = predicate->child[0];
        invertsResult = isOpcode(predicate, B3_NotEqual);
    } else if (!isOpcode(predicate, B3_AtomicWeakCAS) || crossesInterference(predicate))
        return false;
    commitInternal(predicate);
    commitInternal(cas);
    B3LowerToAir_appendCAS(l, cas, invertsResult);
    return true;
}

void B3LowerToAir_lowerBranch(B3LowerToAir *l)
{
    B3Value *predicate = l->value->child[0];
    if (canBeInternal(predicate)) {
        if (B3LowerToAir_isARM64 && (tryEmitConditionalCompareChain(l, predicate) || tryEmitXorOrChainBranch(l, predicate)))
            return;
        if (isOpcode(predicate, B3_BitAnd) ? tryAppendBranchTestBit(l, predicate) : tryAppendBranchOnCAS(l, predicate))
            return;
    }
    B3LowerToAir_appendInst(l, createGenericCompare(l, ForBranch, predicate));
}

static bool isARM64_LSE(void) { return B3LowerToAir_isARM64 && (CPUFeatures_supported() & CPU_ARM64_LSE); }
static AirOpcode loadLinkOpcode(Width width, bool fence) { return fence ? Air_opcodeForWidth(LoadLinkAcq, width) : Air_opcodeForWidth(LoadLink, width); }
static AirOpcode storeCondOpcode(Width width, bool fence) { return fence ? Air_opcodeForWidth(StoreCondRel, width) : Air_opcodeForWidth(StoreCond, width); }
static AirFrequentedBlock normally(AirBasicBlock *block) { return (AirFrequentedBlock){ block, FrequencyClass_Normal }; }

static void appendCASOfX86(B3LowerToAir *l, B3Value *atomic, bool inverted, AirArg address, AirArg newValue, AirArg oldResult, AirArg boolResult)
{
#if defined(__x86_64__) || defined(_M_X64)
    Width width = (Width)((B3MemoryValue *)atomic)->accessWidth;
    AirOpcode move = Air_relaxedMoveForType(B3LowerToAir_accessType(atomic));
    AirArg eax = lower_reg(X86_eax);
    B3LowerToAir_moveToTmp(l, move, B3LowerToAir_immOrTmpOrZeroReg(l, atomic->child[0]), eax.base);
    if (isOpcode(l->value, B3_AtomicStrongCAS)) {
        appendTrapping(Air_opcodeForWidth(AtomicStrongCAS, width), l->value, eax, newValue, address);
        append(move, eax, oldResult);
    } else if (isOpcode(l->value, B3_Branch)) {
        AirBasicBlock *block = l->blockToBlock[l->block->index];
        AirFrequentedBlock success = block->successors.data[inverted], failure = block->successors.data[!inverted];
        appendTrapping(Air_opcodeForWidth(BranchAtomicStrongCAS, width), l->value, AirArg_statusCond(Success), eax, newValue, address);
        AirBasicBlock_setSuccessors(block, success, failure);
    } else
        appendTrapping(Air_opcodeForWidth(AtomicStrongCAS, width), l->value, AirArg_statusCond(inverted ? Failure : Success), eax, newValue, address, boolResult);
#endif
}

static void appendCASOfLSE(B3LowerToAir *l, B3Value *atomic, bool inverted, AirArg address, AirArg expected, AirArg newValue, AirArg oldResult, AirArg boolResult)
{
    Width width = (Width)((B3MemoryValue *)atomic)->accessWidth;
    bool isBranch = isOpcode(l->value, B3_Branch);
    if (isBranch && width < Width32)
        append(width == Width8 ? Air_ZeroExtend8To32 : Air_ZeroExtend16To32, expected, expected);
    append(Air_relaxedMoveForType(B3LowerToAir_accessType(atomic)), expected, oldResult);
    appendTrapping(Air_opcodeForWidth(AtomicStrongCAS, width), l->value, oldResult, newValue, address);
    if (isOpcode(l->value, B3_AtomicStrongCAS))
        return;
    if (isBranch) {
        AirBasicBlock *block = l->blockToBlock[l->block->index];
        AirFrequentedBlock success = block->successors.data[inverted], failure = block->successors.data[!inverted];
        appendTrapping(Air_opcodeForCanonicalWidth(Branch, width), l->value, AirArg_relCond(Equal), oldResult, expected);
        AirBasicBlock_setSuccessors(block, success, failure);
        return;
    }
    append(Air_opcodeForCanonicalWidth(Compare, width), AirArg_relCond(inverted ? NotEqual : Equal), oldResult, expected, boolResult);
}

/// #reloop: load link, branch to the failure if it is another value. #store: store conditional. On success #success (strong) or straight on (weak), on failure #reloop (strong) or on.
/// #fail: the answer of a failure. A strong one with a fence stores the old value again when it fails, #strongFail.
static void appendCASOfLoadLink(B3LowerToAir *l, B3Value *atomic, bool inverted, AirArg address, AirArg expected, AirArg newValue, AirArg oldResult, AirArg boolResult, AirArg successResult)
{
    Width width = (Width)((B3MemoryValue *)atomic)->accessWidth;
    bool isBranch = isOpcode(l->value, B3_Branch), isStrong = isOpcode(atomic, B3_AtomicStrongCAS), hasFence = B3LowerToAir_hasFence(atomic);
    AirBasicBlock *block = l->blockToBlock[l->block->index];
    AirFrequentedBlock success = { 0 }, failure = { 0 };
    if (isBranch)
        success = block->successors.data[inverted], failure = block->successors.data[!inverted];
    AirBasicBlock *reloopBlock = B3LowerToAir_newBlock(l), *storeBlock = B3LowerToAir_newBlock(l), *successBlock = !isBranch && isStrong ? B3LowerToAir_newBlock(l) : NULL,
                  *failBlock = !isBranch ? B3LowerToAir_newBlock(l) : NULL, *strongFailBlock = isStrong && hasFence ? B3LowerToAir_newBlock(l) : NULL, *beginBlock, *doneBlock;
    if (!isBranch)
        failure = normally(failBlock);
    B3LowerToAir_splitBlock(l, &beginBlock, &doneBlock);
    lower_appendBare(Air_Jump);
    AirBasicBlock_setSuccessor(beginBlock, normally(reloopBlock));

    appendTrappingTo(reloopBlock, loadLinkOpcode(width, hasFence), address, oldResult);
    appendTo(reloopBlock, Air_opcodeForCanonicalWidth(Branch, width), AirArg_relCond(NotEqual), oldResult, expected);
    AirBasicBlock_setSuccessors(reloopBlock, strongFailBlock ? normally(strongFailBlock) : failure, normally(storeBlock));

    appendTrappingTo(storeBlock, storeCondOpcode(width, hasFence), newValue, address, successResult);
    if (isBranch) {
        appendTo(storeBlock, Air_BranchTest32, AirArg_resCond(Zero), boolResult, boolResult);
        AirBasicBlock_setSuccessors(storeBlock, success, isStrong ? normally(reloopBlock) : failure);
        doneBlock->successors.size = 0;
        B3_check(!doneBlock->insts.size, "something behind a branch");
        AirBasicBlock_append(doneBlock, AirInst_make(l->code, Air_Oops, l->value, 0, NULL));
    } else {
        if (isStrong) {
            appendTo(storeBlock, Air_BranchTest32, AirArg_resCond(Zero), successResult, successResult);
            AirBasicBlock_setSuccessors(storeBlock, normally(successBlock), normally(reloopBlock));
            appendTo(successBlock, Air_Move, AirArg_imm(!inverted), boolResult);
            appendJumpTo(successBlock);
            AirBasicBlock_setSuccessor(successBlock, normally(doneBlock));
        } else {
            if (!inverted)
                appendTo(storeBlock, Air_Xor32, AirArg_bitImm(1), boolResult, boolResult);
            appendJumpTo(storeBlock);
            AirBasicBlock_setSuccessor(storeBlock, normally(doneBlock));
        }
        appendTo(failBlock, Air_Move, AirArg_imm(inverted), boolResult);
        appendJumpTo(failBlock);
        AirBasicBlock_setSuccessor(failBlock, normally(doneBlock));
    }
    if (strongFailBlock) {
        AirArg status = newGPTmp();
        appendTrappingTo(strongFailBlock, storeCondOpcode(width, hasFence), oldResult, address, status);
        appendTo(strongFailBlock, Air_BranchTest32, AirArg_resCond(Zero), status, status);
        AirBasicBlock_setSuccessors(strongFailBlock, failure, normally(reloopBlock));
    }
}

/// AtomicWeakCAS, AtomicStrongCAS, BitXor(AtomicWeakCAS, 1), Equal and NotEqual of a strong one and what it expected, and a Branch on each of them. `l->value` is what is lowered, and all that is
/// taken in is committed already.
void B3LowerToAir_appendCAS(B3LowerToAir *l, B3Value *atomic, bool inverted)
{
    bool isBranch = isOpcode(l->value, B3_Branch), isStrong = isOpcode(atomic, B3_AtomicStrongCAS), returnsOldValue = isOpcode(l->value, B3_AtomicStrongCAS);
    B3_check(!returnsOldValue || !inverted, "an old value cannot be turned round");
    AirArg address = B3LowerToAir_addr(l, atomic, AddrRequestMode_NoRestriction), oldResult, boolResult;
    if (returnsOldValue)
        oldResult = tmp(l->value), boolResult = newGPTmp();
    else {
        oldResult = newGPTmp();
        boolResult = isBranch ? newGPTmp() : tmp(l->value);
    }
    AirArg successResult = isStrong && !isBranch ? newGPTmp() : boolResult, expected = tmp(atomic->child[0]), newValue = tmp(atomic->child[1]);
    if (B3LowerToAir_isX86)
        appendCASOfX86(l, atomic, inverted, address, newValue, oldResult, boolResult);
    else if (isARM64_LSE())
        appendCASOfLSE(l, atomic, inverted, address, expected, newValue, oldResult, boolResult);
    else
        appendCASOfLoadLink(l, atomic, inverted, address, expected, newValue, oldResult, boolResult, successResult);
}

/// Nobody wants the old value.
static bool appendVoidAtomic(B3LowerToAir *l, AirOpcode opcode)
{
    B3Value *value = l->value, *operand = value->child[0];
    if (l->useCounts.counts[value->index].numUses)
        return false;
    AirArg address = B3LowerToAir_addr(l, value, AddrRequestMode_NoRestriction);
    bool isNumber = isImm(operand) && isValidForm(opcode, AirArg_Imm, address.kind);
    if (!isNumber && !isValidForm(opcode, AirArg_Tmp, address.kind))
        return false;
    appendTrapping(opcode, value, isNumber ? imm(operand) : tmp(operand), address);
    return true;
}
/// The machine has it with the old value as a result of its own, or in the place of the operand.
static bool appendXchgAtomic(B3LowerToAir *l, AirOpcode opcode)
{
    B3Value *value = l->value;
    AirArg address = B3LowerToAir_addr(l, value, AddrRequestMode_NoRestriction);
    if (isValidForm(opcode, AirArg_Tmp, address.kind, AirArg_Tmp)) {
        AirArg operand = tmp(value->child[0]);
        appendTrapping(opcode, value, operand, address, tmp(value));
        return true;
    }
    if (!isValidForm(opcode, AirArg_Tmp, address.kind))
        return false;
    AirArg operand = tmp(value->child[0]), result = tmp(value);
    append(Air_relaxedMoveForType(value->type), operand, result);
    appendTrapping(opcode, value, result, address);
    return true;
}

/// A loop: load, compute, try to store. `opcode` Air_Nop: the operand itself is stored.
static void appendGeneralAtomic(B3LowerToAir *l, AirOpcode opcode, B3Commutativity commutativity)
{
    B3Value *value = l->value, *operand = value->child[0];
    Width width = (Width)((B3MemoryValue *)value)->accessWidth;
    bool hasFence = B3LowerToAir_hasFence(value);
    AirOpcode move = Air_relaxedMoveForType(value->type);
    AirArg address = B3LowerToAir_addr(l, value, AddrRequestMode_NoRestriction), oldValue = newGPTmp(), newValue = opcode == Air_Nop ? tmp(operand) : newGPTmp();
    append(move, oldValue, tmp(value));
    AirBasicBlock *reloopBlock = B3LowerToAir_newBlock(l), *beginBlock, *doneBlock;
    B3LowerToAir_splitBlock(l, &beginBlock, &doneBlock);
    lower_appendBare(Air_Jump);
    AirBasicBlock_setSuccessor(beginBlock, normally(reloopBlock));

    AirOpcode prepareOpcode = B3LowerToAir_isARM64 ? loadLinkOpcode(width, hasFence) : width == Width8 ? Air_Load8SignedExtendTo32 : width == Width16 ? Air_Load16SignedExtendTo32
        : width == Width32 ? Air_Move32 : Air_Move;
    appendTrappingTo(reloopBlock, prepareOpcode, address, oldValue);
    if (opcode != Air_Nop) {
        AirArg number = imm(operand), bits = B3LowerToAir_bitImm(operand);
        bool isNumber = AirArg_isSet(&number), isCommutative = commutativity == Commutative;
        if (isCommutative && isNumber && isValidForm(opcode, AirArg_Imm, AirArg_Tmp, AirArg_Tmp))
            appendTo(reloopBlock, opcode, number, oldValue, newValue);
        else if (isNumber && isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Tmp))
            appendTo(reloopBlock, opcode, oldValue, number, newValue);
        else if (isCommutative && AirArg_isSet(&bits) && isValidForm(opcode, AirArg_BitImm, AirArg_Tmp, AirArg_Tmp))
            appendTo(reloopBlock, opcode, bits, oldValue, newValue);
        else if (isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp))
            appendTo(reloopBlock, opcode, oldValue, tmp(operand), newValue);
        else {
            appendTo(reloopBlock, move, oldValue, newValue);
            appendTo(reloopBlock, opcode, isNumber && isValidForm(opcode, AirArg_Imm, AirArg_Tmp) ? number : tmp(operand), newValue);
        }
    }
#if defined(__x86_64__) || defined(_M_X64)
    AirArg eax = lower_reg(X86_eax);
    appendTo(reloopBlock, move, oldValue, eax);
    appendTrappingTo(reloopBlock, Air_opcodeForWidth(BranchAtomicStrongCAS, width), AirArg_statusCond(Success), eax, newValue, address);
#else
    AirArg boolResult = newGPTmp();
    appendTrappingTo(reloopBlock, storeCondOpcode(width, hasFence), newValue, address, boolResult);
    appendTo(reloopBlock, Air_BranchTest32, AirArg_resCond(Zero), boolResult, boolResult);
#endif
    AirBasicBlock_setSuccessors(reloopBlock, normally(doneBlock), normally(reloopBlock));
}

static void lowerAtomicAnd(B3LowerToAir *l, Width width)
{
    if (isARM64_LSE()) {
        AirArg address = B3LowerToAir_addr(l, l->value, AddrRequestMode_NoRestriction);
        AirOpcode opcode = Air_opcodeForWidth(AtomicXchgClear, width);
        if (isValidForm(opcode, AirArg_Tmp, address.kind, AirArg_Tmp)) {
            AirArg operand = tmp(l->value->child[0]), result = tmp(l->value);
            append(Air_opcodeForCanonicalWidth(Not, width), operand, result);
            appendTrapping(opcode, l->value, result, address, result);
            return;
        }
    }
    appendGeneralAtomic(l, Air_opcodeForCanonicalWidth(And, width), Commutative);
}

void B3LowerToAir_lowerAtomic(B3LowerToAir *l)
{
    Width width = (Width)((B3MemoryValue *)l->value)->accessWidth;
    switch ((int)l->value->kind.opcode) {
    case B3_AtomicWeakCAS:
    case B3_AtomicStrongCAS:
        B3LowerToAir_appendCAS(l, l->value, false);
        return;
    case B3_AtomicXchgAdd:
        if (!appendVoidAtomic(l, Air_opcodeForWidth(AtomicAdd, width)) && !appendXchgAtomic(l, Air_opcodeForWidth(AtomicXchgAdd, width)))
            appendGeneralAtomic(l, Air_opcodeForCanonicalWidth(Add, width), Commutative);
        return;
    case B3_AtomicXchgSub:
        if (!appendVoidAtomic(l, Air_opcodeForWidth(AtomicSub, width)))
            appendGeneralAtomic(l, Air_opcodeForCanonicalWidth(Sub, width), NotCommutative);
        return;
    case B3_AtomicXchgAnd:
        if (!appendVoidAtomic(l, Air_opcodeForWidth(AtomicAnd, width)))
            lowerAtomicAnd(l, width);
        return;
    case B3_AtomicXchgOr:
        if (!appendVoidAtomic(l, Air_opcodeForWidth(AtomicOr, width)) && !appendXchgAtomic(l, Air_opcodeForWidth(AtomicXchgOr, width)))
            appendGeneralAtomic(l, Air_opcodeForCanonicalWidth(Or, width), Commutative);
        return;
    case B3_AtomicXchgXor:
        if (!appendVoidAtomic(l, Air_opcodeForWidth(AtomicXor, width)) && !appendXchgAtomic(l, Air_opcodeForWidth(AtomicXchgXor, width)))
            appendGeneralAtomic(l, Air_opcodeForCanonicalWidth(Xor, width), Commutative);
        return;
    case B3_AtomicXchg:
        if (!appendXchgAtomic(l, Air_opcodeForWidth(AtomicXchg, width)))
            appendGeneralAtomic(l, Air_Nop, NotCommutative);
        return;
    }
    B3LowerToAir_stop(l, "no atomic");
}
