/// The abstract interpreter and CFA against real values: small random graphs in ThreadedCPS are run on concrete values while objects change their structures at every effect. Each concrete value has to lie
/// in what was proved of it, each edge that is marked as proved has to let the value through, and no place is reached that was proved to be unreachable. The meaning of each node is written here a second
/// time, from the language and not from the interpreter.
#include "testing.h"
#include "dfg_abstract.h"
#include "dfg_phases.h"
#include "operations.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { STRUCTURES = 6, TextStructure = 5, OBJECTS = 4, ARGUMENTS = 2, LOCALS = 3, VARIABLES = ARGUMENTS + LOCALS };
static const bool mayWatch[STRUCTURES] = { true, true, false, true, false, false };
static _Thread_local bool watched[STRUCTURES];
static _Alignas(16) Structure structures[STRUCTURES];
static const ClassInfo objectClass = { .className = "Object", .inheritsJSTypeRange = { 1, 0 } };
uintptr_t structureIDBase;

bool Structure_dfgMayWatch(const Structure *s) { return mayWatch[s - structures]; }
void DFGGraph_watch(DFGGraph *g, Structure *s) { (void)g; watched[s - structures] = true; }
bool DFGGraph_tryWatch(DFGGraph *g, Structure *s) { return Structure_dfgMayWatch(s) && (DFGGraph_watch(g, s), true); }
Structure *DFGGraph_registerStructure(DFGGraph *g, Structure *s) { (void)g; return s; }
void DFGGraph_assertIsRegistered(DFGGraph *g, Structure *s) { (void)g; CHECK(s >= structures && s < structures + STRUCTURES); }
Structure *DFGGraph_stringStructure(DFGGraph *g) { (void)g; return &structures[TextStructure]; }
Structure *DFGGraph_symbolStructure(DFGGraph *g) { (void)g; return &structures[TextStructure]; }
ArrayModes arrayModesFromStructure(const Structure *s) { return UINT32_C(1) << (s->typeInfoBlob & 0x1f); }

/// Nothing here has a name or a call: these stop if somebody asks.
JSAtom CacheableIdentifier_uid(CacheableIdentifier i) { (void)i; abort(); }
bool canUseMegamorphicGetById(JSAtom uid) { (void)uid; abort(); }
bool canUseMegamorphicInById(JSAtom uid) { (void)uid; abort(); }
bool canUseMegamorphicPutById(JSAtom uid) { (void)uid; abort(); }
void CallLinkStatus_filter(CallLinkStatus *s, JSValue callee) { (void)s, (void)callee; abort(); }

/// Objects that a graph names as constants, and every text that a run can have: the answers of typeof, a few others, and those of one letter.
enum { TYPEOF_TEXTS = 8, OTHER_TEXTS = 5, TEXTS = TYPEOF_TEXTS + OTHER_TEXTS };
static JSObject cells[OBJECTS];
static StringImpl letters[TEXTS + 256];
static JSString texts[TEXTS + 256], *singles[256];
static _Thread_local uint32_t *frozenStructures;
static JSValue cellValue(JSCell *cell) { return JSValue_fromCell(cell); }
static bool isObjectCell(const JSCell *cell) { return (uintptr_t)cell >= (uintptr_t)cells && (uintptr_t)cell < (uintptr_t)(cells + OBJECTS); }
static uint32_t objectOf(JSValue v) { return (uint32_t)((JSObject *)JSValue_asCell(v) - cells); }
DFGFrozenValue *DFGGraph_freeze(DFGGraph *g, JSValue v)
{
    DFGFrozenValue *f = Arena_allocate(g->arena, sizeof *f);
    f->value = v;
    f->structure = !JSValue_isCell(v) ? NULL : &structures[isObjectCell(JSValue_asCell(v)) ? frozenStructures[objectOf(v)] : TextStructure];
    Vector_append(g->arena, &g->frozenValues, f);
    return f;
}
JSAtom JSString_tryGetAtomConcurrently(const JSString *s) { return ((const StringImpl *)(s->fiber & ~(uintptr_t)7))->hashAndFlags & StringImpl_flagIsAtom ? 1 : 0; }
JSString *const *VM_singleCharacterStrings(VM *vm) { (void)vm; return singles; }
JSString *VM_typeofString(VM *vm, TypeofType type) { (void)vm; return &texts[type]; }
RealmWatchpointSets *JSGlobalObject_watchpoints(JSGlobalObject *ctx) { (void)ctx; static RealmWatchpointSets sets; return &sets; }
bool DFGGraph_isWatchingGlobalObjectWatchpoint(DFGGraph *g, JSGlobalObject *ctx, WatchpointSet *set) { (void)g, (void)ctx, (void)set; return false; }
double operationMathPow(double x, double y) { return y != y || (fabs(x) == 1 && isinf(y)) ? NAN : pow(x, y); }
double operationRoundDouble(double x) { return isfinite(x) ? copysign(ceil(x) - (ceil(x) - 0.5 > x), x) : x; }
static uint32_t textLength(JSValue v) { return ((const StringImpl *)(((const JSString *)JSValue_asCell(v))->fiber & ~(uintptr_t)7))->length; }
static const char *textLetters(JSValue v) { return ((const StringImpl *)(((const JSString *)JSValue_asCell(v))->fiber & ~(uintptr_t)7))->data; }
static int compareTexts(JSValue a, JSValue b)
{
    const uint32_t x = textLength(a), y = textLength(b);
    const int order = memcmp(textLetters(a), textLetters(b), x < y ? x : y);
    return order ? order : (int)x - (int)y;
}
bool concurrentJSMapHashOfLetters(const StringImpl *s, uint32_t *hash)
{
    *hash = 17;
    for (uint32_t i = 0; i < s->length; i++)
        *hash = *hash * 31 + ((const uint8_t *)s->data)[i];
    return true;
}
bool concurrentJSMapHash(JSValue key, uint32_t *hash)
{
    if (JSValue_isCell(key))
        return !isObjectCell(JSValue_asCell(key)) && concurrentJSMapHashOfLetters((const StringImpl *)(((const JSString *)JSValue_asCell(key))->fiber & ~(uintptr_t)7), hash);
    *hash = (uint32_t)(key ^ key >> 32) * 2654435761u;
    return true;
}

static _Thread_local uint64_t seed;
static uint32_t dice(uint32_t sides)
{
    seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
    return (uint32_t)(seed >> 20) % sides;
}

typedef enum Form { Boxed, Fraction, Whole, Integers, Objects, Texts, FORMS } Form;
typedef enum What { Primitive, Object, Text, Big } What;
typedef struct Real { uint8_t form, what; bool rope; JSValue value; double fraction; int64_t whole; uint32_t object; } Real;
typedef struct Run { DFGGraph g; Arena arena; DFGVariableAccessData *variables[VARIABLES]; uint32_t objectStructure[OBJECTS], frozenStructure[OBJECTS]; bool invalidated; uint32_t initializedAt, concatenatedBytes; Vector(uint32_t) rowForNode; Real *nodes; Real now[VARIABLES]; } Run;

static JSValue boxed(double d) { return d == (double)(int32_t)d && !(d == 0 && signbit(d)) ? JSValue_fromInt32((int32_t)d) : JSValue_fromDouble(purifyNaN(d)); }
static JSValue boxNumber(double d) { return d >= -2147483648.0 && d <= 2147483647.0 ? boxed(d) : JSValue_fromDouble(purifyNaN(d)); }
static Real primitive(JSValue v) { return (Real){ .form = Boxed, .what = Primitive, .value = v }; }
static Real number(double d) { return primitive(boxNumber(d)); }
static Real fraction(double d) { return (Real){ .form = Fraction, .fraction = d }; }
static Real whole(int64_t i) { return (Real){ .form = Whole, .whole = i }; }
static Real text(uint32_t which) { return (Real){ .form = Boxed, .what = Text, .value = cellValue(&texts[which].cell) }; }
static Real randomText(void) { return text(dice(TEXTS)); }
static Real randomReal(void)
{
    static const double numbers[] = { 0, 1, -1, 2, 7, 31, 2147483647, -2147483648.0, 4294967295.0, 0.5, -3.25, 1e300, 2251799813685247.0 };
    switch (dice(12)) {
    case 0: return primitive(ValueTrue);
    case 1: return primitive(ValueFalse);
    case 2: return primitive(ValueUndefined);
    case 3: return primitive(ValueNull);
    case 4: return primitive(JSValue_fromDouble(-0.0));
    case 5: return primitive(JSValue_fromDouble(purifyNaN(NAN)));
    case 6: return primitive(JSValue_fromDouble(5));
    case 7: case 8: return (Real){ .form = Boxed, .what = Object, .object = dice(OBJECTS) };
    case 9: return randomText();
    default: return number(numbers[dice(13)]);
    }
}
static SpeculatedType kindOf(const Real *r)
{
    if (r->form == Fraction)
        return speculationFromValue(JSValue_fromDouble(purifyNaN(r->fraction)));
    if (r->form == Whole)
        return r->whole == (int32_t)r->whole ? SpecInt32AsInt52 : SpecNonInt32AsInt52;
    if (r->what == Primitive)
        return speculationFromValue(r->value);
    if (r->rope)
        return SpecStringUnresolvedVar;
    return r->what == Object ? SpecFinalObject : r->what == Big ? SpecHeapBigInt : JSString_tryGetAtomConcurrently((const JSString *)JSValue_asCell(r->value)) ? SpecStringIdent : SpecStringResolvedVar;
}
static bool lies(const Run *run, const Real *r, const DFGAbstractValue *v)
{
    if (kindOf(r) & ~v->type)
        return false;
    if (v->value != ValueEmpty) {
        double constant = JSValue_isInt32(v->value) ? JSValue_asInt32(v->value) : JSValue_isNumber(v->value) ? JSValue_asDouble(v->value) : 0;
        if (r->form == Fraction)
            return JSValue_isNumber(v->value) && (constant == r->fraction ? signbit(constant) == signbit(r->fraction) : constant != constant && r->fraction != r->fraction);
        if (r->form == Whole)
            return JSValue_isNumber(v->value) && constant == (double)r->whole;
        if (r->what == Object ? !JSValue_isCell(v->value) || v->value != cellValue(&cells[r->object].cell)
                : r->what == Text ? !JSValue_isCell(v->value) || isObjectCell(JSValue_asCell(v->value)) || compareTexts(r->value, v->value) : r->what == Big || r->value != v->value)
            return false;
    }
    if (r->form != Boxed || r->what == Primitive || r->what == Big)
        return true;
    const Structure *s = &structures[r->what == Text ? TextStructure : run->objectStructure[r->object]];
    return DFGStructureAbstractValue_contains(&v->structure, s) && (v->arrayModes & arrayModesFromStructure(s));
}

static DFGNodeOrigin origin = { { NULL, 0 }, { NULL, 0 }, true, false };
static DFGNode *add(Run *run, DFGBasicBlock *b, DFGNodeType op, uint64_t info, DFGNode *a, DFGUseKind useA, DFGNode *c, DFGUseKind useC)
{
    return DFGBasicBlock_appendNode(&run->g, b, op, origin, info, 0, a ? DFGEdge_make(a, useA) : DFG_NO_EDGE, c ? DFGEdge_make(c, useC) : DFG_NO_EDGE, DFG_NO_EDGE);
}
static DFGNode *constant(Run *run, DFGBasicBlock *b, JSValue v) { return add(run, b, DFG_JSConstant, (uintptr_t)DFGGraph_freeze(&run->g, v), NULL, 0, NULL, 0); }

/// Integers and Objects hold values once more that are likely to be of that kind, so that most checks pass and the runs get far.
typedef struct Pool { DFGNode *values[FORMS][64]; uint32_t counts[FORMS]; } Pool;
static DFGNode *pick(Pool *p, Form form) { return p->counts[form] ? p->values[form][dice(p->counts[form])] : NULL; }
static void put(Pool *p, Form form, DFGNode *n)
{
    if (p->counts[form] < 64)
        p->values[form][p->counts[form]++] = n;
}
static DFGNode *likely(Pool *p, Form form) { return p->counts[form] && dice(12) ? pick(p, form) : pick(p, Boxed); }
static void putInteger(Pool *p, DFGNode *n)
{
    put(p, Boxed, n);
    put(p, Integers, n);
}
static StructureSet *randomSet(Run *run)
{
    StructureSet *set = DFGGraph_addStructureSet(&run->g, 8);
    for (uint32_t i = 0, count = 1 + dice(8); i < count; i++) {
        Structure *s = &structures[dice(TextStructure)];
        bool there = false;
        for (uint32_t k = 0; k < set->size; k++)
            there |= set->list[k] == s;
        if (!there)
            set->list[set->size++] = s;
    }
    return set;
}

/// The kinds of nodes as a table: what a random graph takes for the two children, and the form of the result if it is not that of the kind of node.
enum { NONE = 0xff };
typedef struct Row { uint16_t op; uint8_t useA, useB, result; } Row;
static const Row rows[] = {
#define THREE(op) { DFG_##op, Int32Use, Int32Use, NodeResultInt32 }, { DFG_##op, Int52RepUse, Int52RepUse, NodeResultInt52 }, { DFG_##op, DoubleRepUse, DoubleRepUse, NodeResultDouble }
#define UNARY(op, result) { DFG_##op, DoubleRepUse, NONE, result }, { DFG_##op, UntypedUse, NONE, result }
#define COMPARE(op) { DFG_##op, Int32Use, Int32Use, 0 }, { DFG_##op, Int52RepUse, Int52RepUse, 0 }, { DFG_##op, DoubleRepUse, DoubleRepUse, 0 }, { DFG_##op, StringUse, StringUse, 0 }, { DFG_##op, UntypedUse, UntypedUse, 0 }
#define ASK(op) { DFG_##op, UntypedUse, NONE, 0 }
    { DFG_ArithClz32, Int32Use, NONE, 0 }, { DFG_ArithClz32, UntypedUse, NONE, 0 }, { DFG_MakeRope, StringUse, StringUse, 0 }, { DFG_MakeAtomString, StringUse, StringUse, 0 },
    THREE(ArithSub), { DFG_ArithSub, UntypedUse, UntypedUse, 0 }, { DFG_ValueNegate, UntypedUse, NONE, 0 }, { DFG_ArithNegate, Int32Use, NONE, NodeResultInt32 },
    { DFG_ArithNegate, Int52RepUse, NONE, NodeResultInt52 }, { DFG_ArithNegate, DoubleRepUse, NONE, NodeResultDouble },
    { DFG_Inc, Int32Use, NONE, NodeResultInt32 }, { DFG_Inc, DoubleRepUse, NONE, NodeResultDouble }, { DFG_Inc, Int52RepUse, NONE, NodeResultInt52 }, { DFG_Dec, UntypedUse, NONE, 0 }, { DFG_Dec, DoubleRepUse, NONE, NodeResultDouble },
    { DFG_ValuePow, UntypedUse, UntypedUse, 0 }, { DFG_ValueMul, UntypedUse, UntypedUse, 0 }, { DFG_ValueDiv, UntypedUse, UntypedUse, 0 }, { DFG_ValueMod, UntypedUse, UntypedUse, 0 }, THREE(ArithMul), THREE(ArithMod),
    { DFG_ArithDiv, Int32Use, Int32Use, NodeResultInt32 }, { DFG_ArithDiv, DoubleRepUse, DoubleRepUse, NodeResultDouble }, { DFG_ArithMin, Int32Use, Int32Use, NodeResultInt32 },
    { DFG_ArithMin, DoubleRepUse, DoubleRepUse, NodeResultDouble }, { DFG_ArithMax, Int32Use, Int32Use, NodeResultInt32 }, { DFG_ArithMax, DoubleRepUse, DoubleRepUse, NodeResultDouble },
    { DFG_ArithAbs, Int32Use, NONE, NodeResultInt32 }, UNARY(ArithAbs, NodeResultDouble), { DFG_ArithSign, Int32Use, NONE, NodeResultInt32 }, UNARY(ArithSign, NodeResultDouble),
    { DFG_ArithPow, DoubleRepUse, DoubleRepUse, 0 }, { DFG_ArithRandom, NONE, NONE, 0 }, { DFG_DateNow, NONE, NONE, 0 },
    UNARY(ArithRound, 0), UNARY(ArithFloor, 0), UNARY(ArithCeil, 0), UNARY(ArithTrunc, 0), UNARY(ArithSqrt, 0), UNARY(ArithFRound, 0), UNARY(ArithF16Round, 0), UNARY(ArithUnary, 0),
    ASK(ToBoolean), ASK(LogicalNot), ASK(MapHash), ASK(NormalizeMapKey), { DFG_StringValueOf, StringOrOtherUse, NONE, 0 }, { DFG_StringValueOf, UntypedUse, NONE, 0 }, { DFG_StringTrim, StringUse, NONE, 0 },
    { DFG_ToLowerCase, StringUse, NONE, 0 }, { DFG_ToUpperCase, StringUse, NONE, 0 }, ASK(IsEmpty), ASK(TypeOfIsUndefined), ASK(TypeOfIsObject), ASK(TypeOfIsFunction), ASK(IsUndefinedOrNull), ASK(IsBoolean), ASK(IsNumber),
    ASK(NumberIsInteger), ASK(IsObject), ASK(IsCallable), ASK(IsConstructor), ASK(IsCellWithType), ASK(GlobalIsNaN), ASK(GlobalIsFinite), ASK(ArrayIsArray), ASK(NumberIsNaN), ASK(NumberIsFinite), ASK(NumberIsSafeInteger), ASK(TypeOf),
    { DFG_CompareBelow, Int32Use, Int32Use, 0 }, { DFG_CompareBelowEq, Int32Use, Int32Use, 0 }, COMPARE(CompareLess), COMPARE(CompareLessEq), COMPARE(CompareGreater), COMPARE(CompareGreaterEq), COMPARE(CompareEq),
    { DFG_CompareEq, ObjectUse, ObjectUse, 0 }, { DFG_CompareEq, ObjectUse, ObjectOrOtherUse, 0 }, { DFG_CompareEq, BooleanUse, BooleanUse, 0 }, COMPARE(CompareStrictEq), { DFG_CompareStrictEq, ObjectUse, ObjectUse, 0 },
    { DFG_CompareStrictEq, StringUse, UntypedUse, 0 }, { DFG_CompareStrictEq, MiscUse, UntypedUse, 0 }, { DFG_CompareStrictEq, OtherUse, UntypedUse, 0 }, COMPARE(SameValue), ASK(CompareEqPtr),
    { DFG_StringIndexOf, StringUse, StringUse, 0 }, { DFG_StringStartsWith, StringUse, StringUse, 0 }, { DFG_StringEndsWith, StringUse, StringUse, 0 }, { DFG_StringLocaleCompare, StringUse, StringUse, 0 },
    { DFG_StringFromCharCode, Int32Use, NONE, 0 }, { DFG_StringFromCodePoint, UntypedUse, NONE, 0 }, { DFG_StringAt, StringUse, Int32Use, 0 }, { DFG_StringCharAt, StringUse, Int32Use, 0 }, { DFG_StringCharCodeAt, StringUse, Int32Use, 0 },
    { DFG_StringCodePointAt, StringUse, Int32Use, 0 }, { DFG_DoubleRep, NotCellNorBigIntUse, NONE, 0 },
};
static DFGNode *childFor(Run *run, DFGBasicBlock *b, Pool *p, uint8_t use)
{
    if (use == DoubleRepUse && !dice(4)) {
        static const double some[] = { -0.0, 0, -0.0, 0.5, -0.5, 2.5, 3, -1, 1e10, NAN, INFINITY };
        DFGNode *n = add(run, b, DFG_DoubleConstant, (uintptr_t)DFGGraph_freeze(&run->g, JSValue_fromDouble(purifyNaN(some[dice(11)]))), NULL, 0, NULL, 0);
        put(p, Fraction, n);
        return n;
    }
    if (use == UntypedUse) {
        const JSValue some[] = { ValueNull, ValueUndefined, ValueTrue, JSValue_fromDouble(-0.0), JSValue_fromDouble(0.5), JSValue_fromInt32(0), cellValue(&texts[dice(TEXTS)].cell), cellValue(&cells[dice(OBJECTS)].cell) };
        DFGNode *n = pick(p, Fraction), *x = pick(p, Boxed);
        switch (dice(8)) {
        case 0: return constant(run, b, some[dice(8)]);
        case 1: return n ? add(run, b, DFG_ValueRep, dice(2), n, DoubleRepUse, NULL, 0) : x;
        case 2: add(run, b, DFG_Check, 0, x, dice(2) ? MiscUse : NotCellUse, NULL, 0); return x;
        }
    }
    if (use == Int32Use && !dice(6))
        return constant(run, b, JSValue_fromInt32((const int32_t[]){ 0, -1, INT32_MIN, 3 }[dice(4)]));
    if (use == Int52RepUse && !dice(4)) {
        static const double some[] = { 0, 1, -1, 7, 4294967296.0, 1125899906842624.0 };
        DFGNode *n = add(run, b, DFG_Int52Constant, (uintptr_t)DFGGraph_freeze(&run->g, boxNumber(some[dice(6)])), NULL, 0, NULL, 0);
        put(p, Whole, n);
        return n;
    }
    if ((use == StringUse || use == StringOrOtherUse) && !dice(3))
        return constant(run, b, cellValue(&texts[dice(TEXTS)].cell));
    return use == DoubleRepUse ? pick(p, Fraction) : use == Int52RepUse ? pick(p, Whole) : use == Int32Use ? likely(p, Integers) : use == StringUse ? likely(p, Texts)
        : use == ObjectUse || use == ObjectOrOtherUse || !dice(5) ? likely(p, Objects) : !dice(5) ? likely(p, Texts) : pick(p, Boxed);
}
static uint64_t infoFor(const Row *row)
{
    static const uint8_t ranges[][2] = { { FinalObjectType, FinalObjectType }, { StringType, StringType }, { FirstObjectType, LastObjectType }, { HeapBigIntType, HeapBigIntType }, { JSFunctionType, JSFunctionType } };
    switch (row->op) {
    case DFG_ArithSub: case DFG_ArithNegate: case DFG_ArithMul: case DFG_ArithDiv: case DFG_ArithMod: case DFG_ArithAbs:
        return row->useA == Int32Use ? ArithMode_Unchecked + dice(3) : row->useA == Int52RepUse ? ArithMode_CheckOverflow + dice(2) : ArithMode_NotSet;
    case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: return row->useA == UntypedUse ? ArithRoundingMode_Double : dice(3);
    case DFG_ArithUnary: return dice(19);
    case DFG_CompareEqPtr: return dice(OBJECTS);
    case DFG_IsCellWithType: { const uint8_t *range = ranges[dice(5)]; return range[0] | (uint32_t)range[1] << 8; }
    case DFG_StringAt: return DFGArrayMode_make(Array_String, Array_NonArray, dice(2) ? Array_OutOfBounds : Array_InBounds, Array_AsIs, Array_Read).word;
    case DFG_StringCharAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt: return DFGArrayMode_make(Array_String, Array_NonArray, Array_InBounds, Array_AsIs, Array_Read).word;
    default: return 0;
    }
}
enum { rowCount = sizeof rows / sizeof *rows };
static _Thread_local uint32_t rowsMade[rowCount], rowsRun[rowCount], rowsFolded[rowCount];
static uint32_t rowOf(const Run *run, const DFGNode *node)
{
    return node->index < run->rowForNode.size ? run->rowForNode.data[node->index] : 0;
}
static DFGNode *addRow(Run *run, DFGBasicBlock *b, Pool *p, uint32_t which, DFGNode *x, DFGNode *y, uint64_t info);
static void randomRow(Run *run, DFGBasicBlock *b, Pool *p)
{
    const uint32_t which = dice(sizeof rows / sizeof *rows);
    const Row *row = &rows[which];
    DFGNode *x = row->useA == NONE ? NULL : childFor(run, b, p, row->useA), *y = row->useB == NONE ? NULL : row->useB == row->useA && !dice(6) ? x : childFor(run, b, p, row->useB);
    if ((row->useA != NONE && !x) || (row->useB != NONE && !y))
        return;
    addRow(run, b, p, which, x, y, infoFor(row));
}
static DFGNode *addRow(Run *run, DFGBasicBlock *b, Pool *p, uint32_t which, DFGNode *x, DFGNode *y, uint64_t info)
{
    const Row *row = &rows[which];
    if (row->op == DFG_CompareEqPtr)
        info = (uintptr_t)DFGGraph_freeze(&run->g, cellValue(&cells[info].cell));
    DFGNode *n;
    if (DFG_defaultFlags[row->op] & NodeHasVarArgs) {
        const uint32_t first = run->g.varArgChildren.size;
        Vector_append(&run->arena, &run->g.varArgChildren, DFGEdge_make(x, row->useA));
        if (y)
            Vector_append(&run->arena, &run->g.varArgChildren, DFGEdge_make(y, row->useB));
        n = DFGGraph_addVarArgNode(&run->g, row->op, origin, info, 0, first, y ? 2 : 1);
        DFGBasicBlock_append(&run->g, b, n);
    } else
        n = add(run, b, row->op, info, x, row->useA, y, row->useB);
    Vector_resize(&run->arena, &run->rowForNode, n->index + 1);
    run->rowForNode.data[n->index] = which + 1;
    rowsMade[which]++;
    uint8_t result = row->result;
    if (row->useA == DoubleRepUse && (row->op == DFG_ArithRound || row->op == DFG_ArithFloor || row->op == DFG_ArithCeil || row->op == DFG_ArithTrunc))
        result = info == ArithRoundingMode_Double ? NodeResultDouble : NodeResultInt32;
    if (result)
        DFGNode_setResult(n, result);
    result = n->flags & NodeResultMask;
    if (result == NodeResultDouble || result == NodeResultInt52)
        put(p, result == NodeResultDouble ? Fraction : Whole, n);
    else if (result == NodeResultInt32)
        putInteger(p, n);
    else {
        put(p, Boxed, n);
        if (row->useA == StringUse || row->op == DFG_TypeOf || row->op == DFG_StringFromCodePoint)
            put(p, Texts, n);
    }
    return n;
}

static void randomNode(Run *run, DFGBasicBlock *b, Pool *p)
{
    static const DFGNodeType generic[] = { DFG_ValueAdd, DFG_ValueSub, DFG_ValueBitAnd, DFG_ValueBitOr, DFG_ValueBitXor, DFG_ValueBitLShift, DFG_ValueBitRShift, DFG_ValueBitURShift };
    static const DFGNodeType bits[] = { DFG_ArithBitAnd, DFG_ArithBitOr, DFG_ArithBitXor, DFG_ArithBitLShift, DFG_ArithBitRShift, DFG_ArithBitURShift };
    static const DFGUseKind checks[] = { Int32Use, NumberUse, BooleanUse, CellUse, CellOrOtherUse, ObjectUse, StringUse, OtherUse, NotCellUse, MiscUse, RealNumberUse, FinalObjectUse };
    DFGNode *x = pick(p, Boxed), *y = pick(p, Boxed), *n, *object = likely(p, Objects), *i = likely(p, Integers), *j = likely(p, Integers);
    if (!dice(3)) {
        randomRow(run, b, p);
        return;
    }
    switch (dice(26)) {
    case 24: put(p, Boxed, n = constant(run, b, cellValue(&cells[dice(OBJECTS)].cell))), put(p, Objects, n); return;
    case 25: put(p, Boxed, n = constant(run, b, cellValue(&texts[dice(TEXTS)].cell))), put(p, Texts, n); return;
    case 0: put(p, Boxed, add(run, b, generic[dice(8)], 0, dice(3) ? x : object, UntypedUse, y, UntypedUse)); return;
    case 1:
        if (!dice(4)) {
            i = add(run, b, DFG_ArithBitAnd, 0, i, Int32Use, constant(run, b, JSValue_fromInt32(1)), Int32Use);
            j = constant(run, b, JSValue_fromInt32((int32_t)dice(5) - 1));
        }
        putInteger(p, add(run, b, bits[dice(6)], 0, i, Int32Use, j, Int32Use));
        return;
    case 2: putInteger(p, add(run, b, DFG_ArithAdd, dice(2) ? ArithMode_CheckOverflow : ArithMode_Unchecked, i, Int32Use, j, Int32Use)); return;
    case 3:
        if (dice(2))
            putInteger(p, add(run, b, DFG_ArithBitNot, 0, i, Int32Use, NULL, 0));
        else
            put(p, Boxed, add(run, b, DFG_ValueBitNot, 0, dice(2) ? x : object, UntypedUse, NULL, 0));
        return;
    case 4: put(p, Boxed, add(run, b, DFG_UInt32ToNumber, ArithMode_CheckOverflow, i, Int32Use, NULL, 0)); return;
    case 5:
        n = add(run, b, DFG_UInt32ToNumber, ArithMode_DoOverflow, i, Int32Use, NULL, 0);
        DFGNode_setResult(n, NodeResultInt52);
        put(p, Whole, n);
        return;
    case 6: put(p, Fraction, add(run, b, DFG_DoubleRep, 0, !dice(4) ? constant(run, b, JSValue_fromDouble(-0.0)) : dice(3) ? i : x, dice(3) ? NotCellNorBigIntUse : dice(2) ? NumberUse : RealNumberUse, NULL, 0)); return;
    case 7: put(p, Whole, add(run, b, DFG_Int52Rep, 0, i, dice(2) ? Int32Use : AnyIntUse, NULL, 0)); return;
    case 8:
        if ((n = pick(p, Fraction)))
            put(p, Boxed, add(run, b, DFG_ValueRep, dice(2), n, DoubleRepUse, NULL, 0));
        return;
    case 9:
        if ((n = pick(p, Whole)))
            put(p, Boxed, add(run, b, DFG_ValueRep, 0, n, Int52RepUse, NULL, 0));
        return;
    case 10:
        if ((n = pick(p, Fraction))) {
            n = add(run, b, DFG_ArithAdd, 0, n, DoubleRepUse, pick(p, Fraction), DoubleRepUse);
            DFGNode_setResult(n, NodeResultDouble);
            put(p, Fraction, n);
        }
        return;
    case 11:
        if ((n = pick(p, Whole))) {
            n = add(run, b, DFG_ArithAdd, ArithMode_CheckOverflow, n, Int52RepUse, pick(p, Whole), Int52RepUse);
            DFGNode_setResult(n, NodeResultInt52);
            put(p, Whole, n);
        }
        return;
    case 12: put(p, Boxed, add(run, b, DFG_ValueToInt32, 0, x, dice(5) ? NotCellUse : BooleanUse, NULL, 0)); return;
    case 13: putInteger(p, add(run, b, DFG_BooleanToNumber, 0, x, dice(5) ? UntypedUse : BooleanUse, NULL, 0)); return;
    case 14: case 15: add(run, b, DFG_CheckStructure, (uintptr_t)randomSet(run), object, dice(2) ? CellUse : CellOrOtherUse, NULL, 0); return;
    case 16: add(run, b, DFG_InvalidationPoint, 0, NULL, 0, NULL, 0); return;
    case 19: case 20: add(run, b, DFG_ValueAdd, 0, object, UntypedUse, y, UntypedUse); return;
    case 17: add(run, b, DFG_Check, 0, x, checks[dice(12)], NULL, 0); return;
    case 18: case 21: case 22: case 23: {
        const JSValue some[] = { ValueTrue, ValueNull, ValueUndefined, JSValue_fromDouble(0.5), JSValue_fromDouble(-0.0), JSValue_fromDouble(purifyNaN(NAN)), JSValue_fromInt32(INT32_MAX), JSValue_fromInt32(INT32_MIN) };
        if (dice(2))
            putInteger(p, constant(run, b, JSValue_fromInt32((int32_t)dice(4) - 1)));
        else
            put(p, Boxed, constant(run, b, some[dice(8)]));
        return;
    }
    }
}

static DFGOperand operandOf(uint32_t i) { return i < ARGUMENTS ? (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)i } : (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)(i - ARGUMENTS) }; }
static void connect(Run *run, DFGBasicBlock *from, DFGBasicBlock *to)
{
    Vector_for(&to->predecessors, i) {
        if (to->predecessors.data[i] == from)
            return;
    }
    Vector_append(&run->arena, &to->predecessors, from);
}

static void startGraph(Run *run, uint32_t count)
{
    DFGGraph *g = &run->g;
    memset(run, 0, sizeof *run);
    memset(watched, 0, sizeof watched);
    for (uint32_t i = 0; i < OBJECTS; i++)
        run->frozenStructure[i] = dice(TextStructure);
    frozenStructures = run->frozenStructure;
    static _Thread_local CodeBlock code;
    code.globalObject = (JSGlobalObject *)&code;
    Arena_begin(&run->arena);
    DFGGraph_init(g, &run->arena);
    g->profiledBlock = g->codeBlock = &code;
    g->operands = (DFGOperandCounts){ ARGUMENTS, LOCALS, 0 };
    g->form = DFG_ThreadedCPS;
    g->planStage = DFG_AfterFixup;
    g->unificationState = DFG_GloballyUnified;
    for (uint32_t i = 0; i < VARIABLES; i++) {
        run->variables[i] = DFGGraph_addVariableAccessData(g, operandOf(i));
        DFGVariableAccessData_predict(run->variables[i], SpecBytecodeTop);
    }
    for (uint32_t i = 0; i < count; i++) {
        DFGBasicBlock *b = DFGBasicBlock_new(g, i, 1);
        b->index = i;
        b->isReachable = true;
        Vector_append(&run->arena, &g->blocks, b);
    }
}
static void endGraph(Run *run, DFGNode **arguments)
{
    DFGGraph *g = &run->g;
    Vector_append(&run->arena, &g->roots, g->blocks.data[0]);
    __typeof__(*g->rootToArguments.data) root = { g->blocks.data[0], arguments };
    Vector_append(&run->arena, &g->rootToArguments, root);
}
/// The first block, with its arguments and every local undefined.
static DFGNode **firstBlock(Run *run)
{
    DFGBasicBlock *b = run->g.blocks.data[0];
    DFGNode **arguments = Arena_allocate(&run->arena, ARGUMENTS * sizeof *arguments);
    for (uint32_t v = 0; v < VARIABLES; v++) {
        const uint64_t info = (uintptr_t)run->variables[v];
        if (v < ARGUMENTS)
            arguments[v] = b->variablesAtHead[v] = b->variablesAtTail[v] = add(run, b, DFG_SetArgumentDefinitely, info, NULL, 0, NULL, 0);
        else
            b->variablesAtTail[v] = add(run, b, DFG_SetLocal, info, constant(run, b, ValueUndefined), UntypedUse, NULL, 0);
    }
    run->initializedAt = b->nodes.size;
    return arguments;
}
/// The phis at the head of a later block.
static void laterBlock(Run *run, DFGBasicBlock *b)
{
    for (uint32_t v = 0; v < VARIABLES; v++) {
        DFGNode *phi = DFGGraph_addNode(&run->g, DFG_Phi, origin, (uintptr_t)run->variables[v], 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        Vector_append(&run->arena, &b->phis, phi);
        b->variablesAtHead[v] = b->variablesAtTail[v] = phi;
    }
}
static void makeGraph(Run *run)
{
    DFGGraph *g = &run->g;
    const uint32_t count = 1 + dice(5);
    startGraph(run, count);
    DFGNode **arguments = Arena_allocate(&run->arena, ARGUMENTS * sizeof *arguments);
    for (uint32_t i = 0; i < count; i++) {
        DFGBasicBlock *b = g->blocks.data[i];
        Pool pool = { 0 };
        b->isReachable = true;
        for (uint32_t v = 0; v < VARIABLES; v++) {
            const uint64_t info = (uintptr_t)run->variables[v];
            DFGNode *head;
            if (i || v < ARGUMENTS) {
                if (i) {
                    head = DFGGraph_addNode(g, DFG_Phi, origin, info, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
                    Vector_append(&run->arena, &b->phis, head);
                } else
                    arguments[v] = head = add(run, b, DFG_SetArgumentDefinitely, info, NULL, 0, NULL, 0);
                b->variablesAtHead[v] = b->variablesAtTail[v] = head;
                if (dice(4)) {
                    DFGNode *load = add(run, b, DFG_GetLocal, info, head, UntypedUse, NULL, 0);
                    b->variablesAtTail[v] = load;
                    put(&pool, Boxed, load);
                    if (!v)
                        put(&pool, Objects, load);
                    else
                        put(&pool, Integers, load);
                }
            } else {
                DFGNode *start = constant(run, b, dice(2) ? JSValue_fromInt32((int32_t)dice(3)) : ValueUndefined);
                putInteger(&pool, start);
                b->variablesAtTail[v] = add(run, b, DFG_SetLocal, info, start, UntypedUse, NULL, 0);
            }
        }
        if (!i)
            run->initializedAt = b->nodes.size;
        if (!pool.counts[Boxed])
            put(&pool, Boxed, constant(run, b, JSValue_fromInt32(1)));
        for (uint32_t k = dice(14); k--;)
            randomNode(run, b, &pool);
        for (uint32_t k = dice(4); k--;) {
            const uint32_t v = dice(VARIABLES);
            b->variablesAtTail[v] = add(run, b, DFG_SetLocal, (uintptr_t)run->variables[v], dice(4) ? likely(&pool, v ? Integers : Objects) : pick(&pool, Boxed), UntypedUse, NULL, 0);
        }
        const uint32_t end = dice(8);
        if (!end || count == 1)
            add(run, b, DFG_Return, 0, pick(&pool, Boxed), UntypedUse, NULL, 0);
        else {
            DFGBasicBlock *one = g->blocks.data[1 + dice(count - 1)], *two = g->blocks.data[1 + dice(count - 1)];
            if (end < 3)
                add(run, b, DFG_Jump, (uintptr_t)one, NULL, 0, NULL, 0);
            else {
                DFGBranchData *data = Arena_allocate(&run->arena, sizeof *data);
                data->taken.block = one, data->notTaken.block = two;
                add(run, b, DFG_Branch, (uintptr_t)data, pick(&pool, Boxed), UntypedUse, NULL, 0);
                connect(run, b, two);
            }
            connect(run, b, one);
        }
    }
    endGraph(run, arguments);
}

static double toNumber(const Real *r) { return r->value == ValueTrue ? 1 : r->value == ValueFalse || r->value == ValueNull ? 0 : r->value == ValueUndefined ? NAN : JSValue_isInt32(r->value) ? JSValue_asInt32(r->value) : JSValue_asDouble(r->value); }
static int32_t toWhole(double d) { return isfinite(d) ? (int32_t)(uint32_t)(int64_t)fmod(trunc(d), 4294967296.0) : 0; }
static bool truth(const Real *r) { return r->what == Primitive ? toNumber(r) != 0 && !isnan(toNumber(r)) : r->what == Text ? textLength(r->value) != 0 : r->what == Object || r->whole != 0; }
static _Thread_local uint32_t effects, invalidations;
static void scriptRuns(Run *run)
{
    effects++;
    for (uint32_t i = 0; i < OBJECTS; i++) {
        if (dice(2))
            continue;
        invalidations += watched[run->objectStructure[i]] && !run->invalidated;
        run->invalidated |= watched[run->objectStructure[i]];
        run->objectStructure[i] = dice(TextStructure);
    }
}
static int32_t bitOperation(uint16_t op, int32_t a, int32_t b)
{
    switch (op) {
    case DFG_ValueBitAnd: case DFG_ArithBitAnd: return a & b;
    case DFG_ValueBitOr: case DFG_ArithBitOr: return a | b;
    case DFG_ValueBitXor: case DFG_ArithBitXor: return a ^ b;
    case DFG_ValueBitLShift: case DFG_ArithBitLShift: return (int32_t)((uint32_t)a << (b & 31));
    case DFG_ValueBitRShift: case DFG_ArithBitRShift: return a >> (b & 31);
    default: return (int32_t)((uint32_t)a >> (b & 31));
    }
}
static bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

static double radixNumber(const char *data, uint32_t length, unsigned width)
{
    uint64_t significand = 0;
    int bits = 0;
    bool guard = false, sticky = false;
    for (uint32_t i = 0; i < length; i++) {
        char c = data[i];
        if (c >= 'A' && c <= 'F')
            c += 32;
        unsigned digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
        if (digit >= (1u << width))
            return NAN;
        for (unsigned j = width; j--;) {
            unsigned bit = (digit >> j) & 1;
            if ((!bits && !bit) || bits > DBL_MAX_EXP)
                continue;
            if (bits < DBL_MANT_DIG)
                significand = (significand << 1) | bit;
            else if (bits == DBL_MANT_DIG)
                guard = bit;
            else
                sticky |= bit;
            bits++;
        }
    }
    if (bits > DBL_MAX_EXP)
        return INFINITY;
    if (bits <= DBL_MANT_DIG)
        return (double)significand;
    if (guard && (sticky || (significand & 1)))
        significand++;
    return ldexp((double)significand, bits - DBL_MANT_DIG);
}

static double textNumber(Run *run, JSValue value)
{
    const char *data = textLetters(value);
    uint32_t length = textLength(value);
    while (length && space(*data))
        data++, length--;
    while (length && space(data[length - 1]))
        length--;
    if (!length)
        return 0;
    if (length > 2 && data[0] == '0') {
        char prefix = data[1] | 32;
        unsigned width = prefix == 'b' ? 1 : prefix == 'o' ? 3 : prefix == 'x' ? 4 : 0;
        if (width)
            return radixNumber(data + 2, length - 2, width);
    }
    uint32_t sign = data[0] == '-' || data[0] == '+';
    if (length == 8 + sign && !memcmp(data + sign, "Infinity", 8))
        return data[0] == '-' ? -INFINITY : INFINITY;
    for (uint32_t i = 0; i < length; i++) {
        char c = data[i];
        if ((c < '0' || c > '9') && c != 'e' && c != 'E' && c != '.' && c != '+' && c != '-')
            return NAN;
    }
    char *copy = Arena_allocate(&run->arena, (size_t)length + 1), *end;
    memcpy(copy, data, length);
    copy[length] = 0;
    double result = strtod(copy, &end);
    return end == copy + length ? result : NAN;
}

/// `CheckFails`: an edge does not let the value through, or the node does nothing but ask. `Exits`: the node itself can not give a result, or throws.
typedef enum Outcome { GoesOn, CheckFails, Exits, Unmodeled } Outcome;
static DFGUseKind use1(const DFGNode *n) { return DFGEdge_useKind(n->children.child[0]); }
static double plain(const Real *r) { return r->form == Fraction ? r->fraction : r->form == Whole ? (double)r->whole : toNumber(r); }
/// ToNumeric: false if it throws, or if a big number came out and `big` is not there to take it.
static bool numeric(Run *run, const Real *r, double *to, bool *big)
{
    if (r->form == Boxed && r->what != Primitive) {
        if (r->what == Object)
            scriptRuns(run);
        const bool isBig = r->what == Big || (r->what == Object && !dice(3));
        if (big)
            *big = isBig;
        else if (isBig)
            return false;
        *to = r->what == Text ? textNumber(run, r->value) : r->what == Big ? (double)r->whole : !isBig && dice(2) ? 0.5 : (double)dice(9) - 3;
        return true;
    }
    if (big)
        *big = false;
    *to = plain(r);
    return true;
}
/// The result in the form that the node has. False if it does not fit.
static bool give(const DFGNode *n, Real *to, double d)
{
    const uint32_t form = n->flags & NodeResultMask;
    if (form == NodeResultDouble)
        *to = fraction(d);
    else if (form == NodeResultInt52) {
        if (d != trunc(d) || d >= 2251799813685248.0 || d < -2251799813685248.0)
            return false;
        *to = whole((int64_t)d);
    } else if (form == NodeResultInt32) {
        if (d != trunc(d) || d < INT32_MIN || d > INT32_MAX)
            return false;
        *to = primitive(JSValue_fromInt32((int32_t)d));
    } else
        *to = number(d);
    return true;
}
/// Arithmetic on whole numbers with its mode: what does not fit leaves, or is cut to 32 bits.
static bool giveWhole(const DFGNode *n, Real *to, double d, int64_t exact)
{
    if (n->opInfo == ArithMode_Unchecked) {
        *to = primitive(JSValue_fromInt32((int32_t)(uint32_t)(uint64_t)exact));
        return true;
    }
    return !(n->opInfo == ArithMode_CheckOverflowAndNegativeZero && d == 0 && signbit(d)) && d == d && give(n, to, d);
}
static double arith(uint16_t op, double x, double y)
{
    switch (op) {
    case DFG_ArithSub: return x - y;
    case DFG_ValueMul: case DFG_ArithMul: return x * y;
    case DFG_ValueDiv: case DFG_ArithDiv: return x / y;
    case DFG_ValueMod: case DFG_ArithMod: return fmod(x, y);
    case DFG_ArithMin: return x != x || y != y ? NAN : x == y ? (signbit(x) ? x : y) : x < y ? x : y;
    case DFG_ArithMax: return x != x || y != y ? NAN : x == y ? (signbit(x) ? y : x) : x > y ? x : y;
    default: return operationMathPow(x, y);
    }
}
static double arithOne(const DFGNode *n, double x)
{
    switch (n->op) {
    case DFG_ArithNegate: case DFG_ValueNegate: return -x;
    case DFG_Inc: return x + 1;
    case DFG_Dec: return x - 1;
    case DFG_ArithAbs: return x < 0 || (x == 0 && signbit(x)) ? -x : x;
    case DFG_ArithSign: return x > 0 ? 1 : x < 0 ? -1 : x;
    case DFG_ArithRound: return x != x || isinf(x) ? x : copysign(floor(x) + (x - floor(x) >= 0.5), x);
    case DFG_ArithFloor: return floor(x);
    case DFG_ArithCeil: return ceil(x);
    case DFG_ArithTrunc: return trunc(x);
    case DFG_ArithSqrt: return sqrt(x);
    case DFG_ArithFRound: return (float)x;
    case DFG_ArithF16Round: return (double)(_Float16)x;
    default: {
        static double (*const functions[])(double) = { sin, sinh, cos, cosh, tan, tanh, asin, asinh, acos, acosh, atan, atanh, log, log10, log2, cbrt, exp, expm1, log1p };
        return functions[n->opInfo](x);
    }
    }
}
typedef enum Answer { No, Yes, Throws, UnknownComparison } Answer;
static bool strictlyEqual(const Real *a, const Real *b, bool sameValue)
{
    if (a->form != Boxed || (a->what == Primitive && JSValue_isNumber(a->value))) {
        if (b->form == Boxed && (b->what != Primitive || !JSValue_isNumber(b->value)))
            return false;
        const double x = plain(a), y = plain(b);
        return sameValue ? (x != x && y != y) || (x == y && signbit(x) == signbit(y)) : x == y;
    }
    if (a->what != b->what)
        return false;
    return a->what == Object ? a->object == b->object : a->what == Text ? !compareTexts(a->value, b->value) : a->what == Big ? a->whole == b->whole : a->value == b->value;
}
static bool isOther(const Real *r) { return r->form == Boxed && r->what == Primitive && (r->value == ValueNull || r->value == ValueUndefined); }
static Real asPrimitive(Run *run, Real r)
{
    if (r.what != Object)
        return r;
    scriptRuns(run);
    int32_t value = (int32_t)dice(9) - 3;
    return !dice(3) ? (Real){ .what = Big, .whole = value } : dice(2) ? number(value) : randomText();
}

static Answer compares(Run *run, uint16_t op, const Real *a, const Real *b)
{
    if (op == DFG_CompareEq) {
        if (isOther(a) || isOther(b))
            return isOther(a) && isOther(b);
        if (a->form == Boxed && a->what == b->what && a->what != Primitive)
            return strictlyEqual(a, b, false);
    } else if (a->form == Boxed && a->what == Text && b->what == Text) {
        const int order = compareTexts(a->value, b->value);
        return op == DFG_CompareLess ? order < 0 : op == DFG_CompareLessEq ? order <= 0 : op == DFG_CompareGreater ? order > 0 : order >= 0;
    }
    if (a->form == Boxed && (a->what == Object || b->what == Object)) {
        Real left = asPrimitive(run, *a);
        if (a->what == Object && !dice(9))
            return Throws;
        Real right = asPrimitive(run, *b);
        if (b->what == Object && !dice(9))
            return Throws;
        return compares(run, op, &left, &right);
    }
    if ((a->what == Big && b->what == Text) || (b->what == Big && a->what == Text))
        return UnknownComparison;
    double x, y;
    bool big;
    numeric(run, a, &x, &big), numeric(run, b, &y, &big);
    return op == DFG_CompareLess ? x < y : op == DFG_CompareLessEq ? x <= y : op == DFG_CompareGreater ? x > y : op == DFG_CompareGreaterEq ? x >= y : x == y;
}
static Real madeText(Run *run, const char *data, uint32_t length, bool atom)
{
    StringImpl *impl = Arena_allocate(&run->arena, sizeof *impl);
    *impl = (StringImpl){ .refCount = 2, .length = length, .data = data, .hashAndFlags = StringImpl_flagIs8Bit | (atom ? StringImpl_flagIsAtom : 0) };
    JSString *string = Arena_allocate(&run->arena, sizeof *string);
    string->cell.type = StringType;
    string->cell.flags = atom ? TypeInfoPerCellBit : 0;
    string->fiber = (uintptr_t)impl;
    return (Real){ .form = Boxed, .what = Text, .value = cellValue(&string->cell) };
}

static Outcome bigResult(Real *to, int64_t value)
{
    if (value < INT32_MIN || value > INT32_MAX)
        return Unmodeled;
    *to = (Real){ .what = Big, .whole = value };
    return GoesOn;
}

static Outcome bigBinary(Real *to, DFGNodeType op, int64_t a, int64_t b)
{
    switch (op) {
    case DFG_ValueAdd: return bigResult(to, a + b);
    case DFG_ValueSub: return bigResult(to, a - b);
    case DFG_ValueMul: return bigResult(to, a * b);
    case DFG_ValueDiv: return b ? bigResult(to, a / b) : Exits;
    case DFG_ValueMod: return b ? bigResult(to, a % b) : Exits;
    case DFG_ValuePow: {
        if (b < 0)
            return Exits;
        if (b > 31)
            return Unmodeled;
        int64_t result = 1;
        while (b--) {
            result *= a;
            if (result < INT32_MIN || result > INT32_MAX)
                return Unmodeled;
        }
        return bigResult(to, result);
    }
    case DFG_ValueBitAnd: return bigResult(to, a & b);
    case DFG_ValueBitOr: return bigResult(to, a | b);
    case DFG_ValueBitXor: return bigResult(to, a ^ b);
    case DFG_ValueBitURShift: return Exits;
    case DFG_ValueBitLShift: case DFG_ValueBitRShift: {
        int64_t shift = op == DFG_ValueBitLShift ? b : -b;
        if (shift <= -31)
            return bigResult(to, a < 0 ? -1 : 0);
        if (shift > 31)
            return a ? Unmodeled : bigResult(to, 0);
        return bigResult(to, shift < 0 ? a >> -shift : a * (INT64_C(1) << shift));
    }
    default: return Unmodeled;
    }
}

static bool asText(Run *run, Real *r)
{
    if (r->what == Text)
        return true;
    char *data = Arena_allocate(&run->arena, 32);
    if (r->what == Big)
        snprintf(data, 32, "%lld", (long long)r->whole);
    else if (!JSValue_isNumber(r->value))
        strcpy(data, r->value == ValueTrue ? "true" : r->value == ValueFalse ? "false" : r->value == ValueNull ? "null" : "undefined");
    else {
        double x = toNumber(r);
        if (isnan(x))
            strcpy(data, "NaN");
        else if (isinf(x))
            strcpy(data, x < 0 ? "-Infinity" : "Infinity");
        else if (fabs(x) <= 9007199254740991.0 && x == trunc(x))
            snprintf(data, 32, "%.0f", x + 0.0);
        else if (fabs(x) < 1e12 && x * 4 == trunc(x * 4))
            snprintf(data, 32, x * 2 == trunc(x * 2) ? "%.1f" : "%.2f", x);
        else
            return false;
    }
    *r = madeText(run, data, (uint32_t)strlen(data), false);
    return true;
}

enum { maxConcatenatedBytes = 65536 };
static Outcome concatenate(Run *run, Real a, Real b, bool atom, Real *to)
{
    uint32_t left = textLength(a.value), right = textLength(b.value);
    if (!atom && (!left || !right)) {
        *to = left ? a : b;
        return GoesOn;
    }
    if ((uint64_t)left + right > maxConcatenatedBytes - run->concatenatedBytes)
        return Unmodeled;
    run->concatenatedBytes += left + right;
    char *data = Arena_allocate(&run->arena, (size_t)left + right + 1);
    memcpy(data, textLetters(a.value), left);
    memcpy(data + left, textLetters(b.value), right);
    *to = madeText(run, data, left + right, atom);
    to->rope = !atom;
    return GoesOn;
}

static Outcome genericResult(Run *run, DFGNodeType op, Real a, Real b, Real *to)
{
    a = asPrimitive(run, a);
    b = asPrimitive(run, b);
    if (op == DFG_ValueAdd && (a.what == Text || b.what == Text)) {
        if (!asText(run, &a) || !asText(run, &b))
            return Unmodeled;
        return concatenate(run, a, b, false, to);
    }
    if (a.what == Big || b.what == Big)
        return a.what == b.what ? bigBinary(to, op, a.whole, b.whole) : Exits;
    double x = a.what == Text ? textNumber(run, a.value) : toNumber(&a);
    double y = b.what == Text ? textNumber(run, b.value) : toNumber(&b);
    *to = op == DFG_ValueAdd ? number(x + y) : op == DFG_ValueSub ? number(x - y) : number(bitOperation(op, toWhole(x), toWhole(y)));
    return GoesOn;
}

static Outcome stepOfRow(Run *run, DFGNode *n, const Real *a, const Real *b, Real *to)
{
    double x = 0, y = 0;
    const bool isNumber = a && (a->form != Boxed || (a->what == Primitive && JSValue_isNumber(a->value))), isObject = a && a->form == Boxed && a->what == Object;
    bool answer;
    switch (n->op) {
    case DFG_DoubleConstant: *to = fraction(toNumber(&(Real){ .value = DFGNode_constant(n)->value })); return GoesOn;
    case DFG_Int52Constant: *to = whole((int64_t)toNumber(&(Real){ .value = DFGNode_constant(n)->value })); return GoesOn;
    case DFG_ArithClz32: {
        if (!numeric(run, a, &x, NULL))
            return Exits;
        uint32_t bits = (uint32_t)toWhole(x), zeros = 0;
        for (; zeros < 32 && !(bits >> 31); zeros++)
            bits <<= 1;
        *to = number(zeros);
        return GoesOn;
    }
    case DFG_MakeRope: case DFG_MakeAtomString:
        return concatenate(run, *a, *b, n->op == DFG_MakeAtomString, to);
    case DFG_StringTrim: {
        const char *data = textLetters(a->value);
        uint32_t start = 0, end = textLength(a->value);
        while (start < end && space(data[start]))
            start++;
        while (end > start && space(data[end - 1]))
            end--;
        *to = !start && end == textLength(a->value) ? *a : madeText(run, data + start, end - start, false);
        return GoesOn;
    }
    case DFG_StringValueOf:
        if (a->what != Text)
            return Exits;
        *to = *a;
        return GoesOn;
    case DFG_ArithSub: case DFG_ArithMul: case DFG_ArithDiv: case DFG_ArithMod: case DFG_ValueMul: case DFG_ValueDiv: case DFG_ValueMod: case DFG_ValuePow: case DFG_ArithPow: case DFG_ArithMin: case DFG_ArithMax: {
        const DFGUseKind use = DFGEdge_useKind(DFGGraph_children(&run->g, n, &(uint32_t){ 0 })[0]);
        bool bigA = false, bigB = false;
        const bool arithSub = n->op == DFG_ArithSub;
        if (!numeric(run, a, &x, arithSub ? NULL : &bigA) || !numeric(run, b, &y, arithSub ? NULL : &bigB) || bigA != bigB)
            return Exits;
        if (bigA)
            return bigBinary(to, n->op, (int64_t)x, (int64_t)y);
        const double d = arith(n->op, x, y);
        if (n->op == DFG_ArithMin || n->op == DFG_ArithMax || (use != Int32Use && use != Int52RepUse))
            return give(n, to, d) ? GoesOn : Exits;
        const int64_t i = (int64_t)x, k = (int64_t)y;
        const bool small = use == Int32Use;
        return giveWhole(n, to, d, !small ? 0 : arithSub ? i - k : n->op == DFG_ArithMul ? i * k : !k ? 0 : n->op == DFG_ArithDiv ? i / k : i % k) ? GoesOn : Exits;
    }
    case DFG_ValueNegate: case DFG_Inc: case DFG_Dec: case DFG_ArithNegate: case DFG_ArithAbs: case DFG_ArithSign: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: case DFG_ArithSqrt:
    case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithUnary: {
        bool big = false;
        const bool mayBeBig = n->op == DFG_ValueNegate || n->op == DFG_Inc || n->op == DFG_Dec;
        if (!numeric(run, a, &x, mayBeBig ? &big : NULL))
            return Exits;
        if (big)
            return bigResult(to, n->op == DFG_ValueNegate ? -(int64_t)x : (int64_t)x + (n->op == DFG_Inc ? 1 : -1));
        const double d = arithOne(n, x);
        if (n->op == DFG_ArithNegate && use1(n) != DoubleRepUse)
            return giveWhole(n, to, d, -(int64_t)x) ? GoesOn : Exits;
        if (n->op == DFG_ArithAbs && use1(n) == Int32Use)
            return giveWhole(n, to, d, (int64_t)d) ? GoesOn : Exits;
        if ((n->op == DFG_ArithRound || n->op == DFG_ArithFloor || n->op == DFG_ArithCeil || n->op == DFG_ArithTrunc) && n->opInfo == ArithRoundingMode_Int32WithNegativeZeroCheck && d == 0 && signbit(d))
            return Exits;
        return give(n, to, d) ? GoesOn : Exits;
    }
    case DFG_ArithRandom: *to = fraction(dice(1000) / 1000.0); return GoesOn;
    case DFG_DateNow: *to = fraction(1.7e12 + dice(1000)); return GoesOn;
    case DFG_ToBoolean: answer = truth(a); break;
    case DFG_LogicalNot: answer = !truth(a); break;
    case DFG_MapHash: {
        uint32_t hash;
        if (a->what == Object)
            hash = a->object;
        else if (a->what == Big)
            hash = (uint32_t)a->whole;
        else if (!concurrentJSMapHash(a->value, &hash))
            return Unmodeled;
        *to = primitive(JSValue_fromInt32((int32_t)hash));
        return GoesOn;
    }
    case DFG_NormalizeMapKey: *to = isNumber ? number(plain(a) + 0) : *a; return GoesOn;
    case DFG_ToLowerCase: case DFG_ToUpperCase: {
        const uint32_t length = textLength(a->value);
        const char *source = textLetters(a->value);
        char *data = Arena_allocate(&run->arena, (size_t)length + 1);
        const bool lower = n->op == DFG_ToLowerCase;
        for (uint32_t i = 0; i < length; i++) {
            const char c = source[i];
            data[i] = lower && c >= 'A' && c <= 'Z' ? c + 32 : !lower && c >= 'a' && c <= 'z' ? c - 32 : c;
        }
        *to = memcmp(data, source, length) ? madeText(run, data, length, false) : *a;
        return GoesOn;
    }
    case DFG_IsEmpty: case DFG_TypeOfIsFunction: case DFG_IsCallable: case DFG_IsConstructor: case DFG_ArrayIsArray: answer = false; break;
    case DFG_TypeOfIsUndefined: answer = a->what == Primitive && a->value == ValueUndefined; break;
    case DFG_TypeOfIsObject: answer = isObject || (a->what == Primitive && a->value == ValueNull); break;
    case DFG_IsUndefinedOrNull: answer = isOther(a); break;
    case DFG_IsBoolean: answer = a->what == Primitive && JSValue_isBoolean(a->value); break;
    case DFG_IsNumber: answer = isNumber; break;
    case DFG_IsObject: answer = isObject; break;
    case DFG_NumberIsInteger: answer = isNumber && isfinite(plain(a)) && floor(plain(a)) == plain(a); break;
    case DFG_NumberIsSafeInteger: answer = isNumber && fabs(plain(a)) < 9007199254740992.0 && floor(plain(a)) == plain(a); break;
    case DFG_NumberIsNaN: answer = isNumber && plain(a) != plain(a); break;
    case DFG_NumberIsFinite: answer = isNumber && plain(a) - plain(a) == 0; break;
    case DFG_IsCellWithType: {
        const uint32_t type = a->what == Object ? FinalObjectType : a->what == Text ? StringType : HeapBigIntType;
        answer = a->what != Primitive && type >= (n->opInfo & 0xff) && type <= n->opInfo >> 8;
        break;
    }
    case DFG_GlobalIsNaN: case DFG_GlobalIsFinite:
        if (!numeric(run, a, &x, NULL))
            return Exits;
        answer = n->op == DFG_GlobalIsNaN ? x != x : x - x == 0;
        break;
    case DFG_TypeOf:
        *to = text(isNumber ? 3 : a->what == Object || (a->what == Primitive && a->value == ValueNull) ? 6 : a->what == Text ? 4 : a->what == Big ? 1 : a->value == ValueUndefined ? 0 : 2);
        return GoesOn;
    case DFG_CompareBelow: answer = (uint32_t)(int32_t)plain(a) < (uint32_t)(int32_t)plain(b); break;
    case DFG_CompareBelowEq: answer = (uint32_t)(int32_t)plain(a) <= (uint32_t)(int32_t)plain(b); break;
    case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq: case DFG_CompareEq: {
        const Answer result = compares(run, n->op, a, b);
        if (result == UnknownComparison)
            return Unmodeled;
        if (result == Throws)
            return Exits;
        answer = result == Yes;
        break;
    }
    case DFG_CompareStrictEq: case DFG_SameValue: answer = strictlyEqual(a, b, n->op == DFG_SameValue); break;
    case DFG_CompareEqPtr: answer = isObject && cellValue(&cells[a->object].cell) == DFGNode_cellOperand(n)->value; break;
    case DFG_StringLocaleCompare:
        if (compareTexts(a->value, b->value))
            return Unmodeled;
        *to = number(0);
        return GoesOn;
    case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_StringIndexOf: {
        const uint32_t length = textLength(a->value), count = textLength(b->value);
        const char *source = textLetters(a->value), *needle = textLetters(b->value);
        if (n->op == DFG_StringIndexOf) {
            *to = number(-1);
            for (uint32_t i = 0; count <= length && i <= length - count; i++) {
                if (!memcmp(source + i, needle, count)) {
                    *to = number(i);
                    break;
                }
            }
            return GoesOn;
        }
        answer = count <= length && !memcmp(source + (n->op == DFG_StringEndsWith ? length - count : 0), needle, count);
        break;
    }
    case DFG_StringFromCharCode: case DFG_StringFromCodePoint:
        if (!numeric(run, a, &x, NULL))
            return Exits;
        if (n->op == DFG_StringFromCharCode)
            x = (uint16_t)toWhole(x);
        else if (!(x >= 0 && x <= 0x10ffff && x == trunc(x)))
            return Exits;
        if (x >= 128)
            return Unmodeled;
        *to = text(TEXTS + (uint32_t)x);
        return GoesOn;
    case DFG_StringAt: case DFG_StringCharAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt: {
        const double length = textLength(a->value);
        double at = plain(b);
        if (n->op == DFG_StringAt && at < 0)
            at += length;
        if (at < 0 || at >= length) {
            if (n->op != DFG_StringAt || DFGNode_arrayMode(n).speculation != Array_OutOfBounds)
                return Exits;
            *to = primitive(ValueUndefined);
            return GoesOn;
        }
        const uint8_t unit = (uint8_t)textLetters(a->value)[(uint32_t)at];
        *to = n->op == DFG_StringAt || n->op == DFG_StringCharAt ? text(TEXTS + unit) : number(unit);
        return GoesOn;
    }
    default: return GoesOn;
    }
    *to = primitive(answer ? ValueTrue : ValueFalse);
    return GoesOn;
}
static Outcome step(Run *run, DFGNode *n)
{
    uint32_t count;
    const DFGEdge *e = DFGGraph_children(&run->g, n, &count);
    const Real *a = count && e[0].word ? &run->nodes[DFGEdge_node(e[0])->index] : NULL;
    const Real *b = count > 1 && e[1].word ? &run->nodes[DFGEdge_node(e[1])->index] : NULL;
    Real *to = &run->nodes[n->index];
    const uint32_t variable = n->op == DFG_GetLocal || n->op == DFG_SetLocal ? DFGOperandCounts_operandIndex(run->g.operands, DFGNode_variableAccessData(n)->operand) : 0;
    for (uint32_t i = 0; i < count && i < 2 && e[i].word; i++) {
        const bool passes = !(kindOf(i ? b : a) & ~DFG_typeFilterFor(DFGEdge_useKind(e[i])));
        CHECK(passes || !DFGEdge_isProved(e[i]));
        if (!passes)
            return CheckFails;
    }
    uint32_t row = rowOf(run, n);
    if (row)
        rowsRun[row - 1]++;
    switch (n->op) {
    case DFG_JSConstant: {
        const JSValue v = DFGNode_constant(n)->value;
        *to = !JSValue_isCell(v) ? primitive(v) : isObjectCell(JSValue_asCell(v)) ? (Real){ .form = Boxed, .what = Object, .object = objectOf(v) } : (Real){ .form = Boxed, .what = Text, .value = v };
        break;
    }
    case DFG_GetLocal: *to = run->now[variable]; break;
    case DFG_SetLocal: run->now[variable] = *a; break;
    case DFG_ValueAdd: case DFG_ValueSub: case DFG_ValueBitAnd: case DFG_ValueBitOr: case DFG_ValueBitXor: case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitURShift: return genericResult(run, n->op, *a, *b, to);
    case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ArithBitLShift: case DFG_ArithBitRShift: case DFG_ArithBitURShift: *to = number(bitOperation(n->op, (int32_t)toNumber(a), (int32_t)toNumber(b))); break;
    case DFG_ArithAdd:
        if (a->form == Fraction)
            *to = fraction(a->fraction + b->fraction);
        else if (a->form == Whole) {
            *to = whole(a->whole + b->whole);
            if (to->whole >= INT64_C(1) << 51 || to->whole < -(INT64_C(1) << 51))
                return Exits;
        } else {
            const double sum = toNumber(a) + toNumber(b);
            if (n->opInfo == ArithMode_CheckOverflow && sum != (double)toWhole(sum))
                return Exits;
            *to = number(toWhole(sum));
        }
        break;
    case DFG_ArithBitNot: *to = number(~(int32_t)toNumber(a)); break;
    case DFG_ValueBitNot: {
        bool big;
        double x;
        if (!numeric(run, a, &x, &big))
            return Exits;
        if (big)
            return bigResult(to, ~(int64_t)x);
        *to = number(~toWhole(x));
        break;
    }
    case DFG_UInt32ToNumber:
        if (n->opInfo == ArithMode_DoOverflow)
            *to = whole((uint32_t)(int32_t)toNumber(a));
        else if (toNumber(a) < 0)
            return Exits;
        else
            *to = *a;
        break;
    case DFG_DoubleRep: *to = fraction(toNumber(a)); break;
    case DFG_Int52Rep: *to = whole((int64_t)toNumber(a)); break;
    case DFG_ValueRep: *to = a->form == Whole ? number((double)a->whole) : n->opInfo ? number(a->fraction) : primitive(JSValue_fromDouble(purifyNaN(a->fraction))); break;
    case DFG_ValueToInt32: *to = number(toWhole(toNumber(a))); break;
    case DFG_BooleanToNumber: *to = a->what == Primitive && (a->value == ValueTrue || a->value == ValueFalse) ? number(a->value == ValueTrue) : *a; break;
    case DFG_CheckStructure: {
        if (a->what == Primitive)
            return a->value == ValueNull || a->value == ValueUndefined ? GoesOn : Exits;
        const StructureSet *set = DFGNode_structureSet(n);
        for (uint32_t i = 0; i < set->size; i++) {
            if (a->what == Object && set->list[i] == &structures[run->objectStructure[a->object]])
                return GoesOn;
        }
        return Exits;
    }
    case DFG_InvalidationPoint: return run->invalidated ? CheckFails : GoesOn;
    case DFG_Return: return CheckFails;
    default: return stepOfRow(run, n, a, b, to);
    }
    return GoesOn;
}

static _Thread_local uint32_t steps, constants, sharp;
static void look(Run *run, DFGInPlaceAbstractState *s, DFGBasicBlock *b, uint32_t until)
{
    DFGAbstractValue *variables = DFGInPlaceAbstractState_variables(s);
    for (uint32_t i = 0; i < VARIABLES; i++) {
        CHECK(lies(run, &run->now[i], &variables[i]));
    }
    for (uint32_t i = 0; i <= until; i++) {
        DFGNode *n = b->nodes.data[i];
        if (!(n->flags & NodeResultMask))
            continue;
        const DFGAbstractValue *v = DFGInPlaceAbstractState_forNode(s, DFGNodeFlowProjection_of(n));
        if (!lies(run, &run->nodes[n->index], v)) {
            char text[1024];
            dumpSpeculation(v->type, text, sizeof text);
            fprintf(stderr, "block %u, behind D@%u %s: D@%u %s is not in %s, value 0x%llx, really form %u what %u value 0x%llx\n", b->index, b->nodes.data[until]->index, DFG_nodeNames[b->nodes.data[until]->op], n->index, DFG_nodeNames[n->op], text,
                (unsigned long long)v->value, run->nodes[n->index].form, run->nodes[n->index].what, (unsigned long long)run->nodes[n->index].value);
            const uint32_t which = run->nodes[n->index].object;
            fprintf(stderr, "structures 0x%llx of %p, array modes 0x%x; object %u has %u and was frozen with %u, watched %u, invalidated %u\n", (unsigned long long)v->structure.word, (void *)structures, v->arrayModes, which, run->objectStructure[which],
                run->frozenStructure[which], watched[run->frozenStructure[which]], run->invalidated);
            for (uint32_t k = 0; k <= until; k++) {
                const DFGNode *before = b->nodes.data[k];
                const DFGEdge *e = before->children.child;
                fprintf(stderr, "  D@%u %s(", before->index, DFG_nodeNames[before->op]);
                for (int c = 0; c < 2 && !(before->flags & NodeHasVarArgs) && e[c].word; c++)
                    fprintf(stderr, "%s:D@%u ", DFG_useKindNames[DFGEdge_useKind(e[c])], DFGEdge_node(e[c])->index);
                fprintf(stderr, ") form %u what %u 0x%llx\n", run->nodes[before->index].form, run->nodes[before->index].what, (unsigned long long)run->nodes[before->index].value);
            }
            CHECK(false);
        }
        constants += v->value != ValueEmpty && n->op != DFG_JSConstant;
        uint32_t row = rowOf(run, n);
        if (row && v->value != ValueEmpty)
            rowsFolded[row - 1]++;
        sharp += DFGStructureAbstractValue_isNeitherClearNorTop(&v->structure);
    }
}
/// Asks for every value at every place once before anything runs. A value is brought up to date only when somebody asks, and only then its structures are watched: a question behind the effect comes too late.
static void askEverything(DFGGraph *g)
{
    DFGInPlaceAbstractState state;
    DFGInPlaceAbstractState_init(&state, g);
    Vector_for(&g->blocks, n) {
        DFGBasicBlock *b = g->blocks.data[n];
        if (!b->cfaHasVisited)
            continue;
        DFGInPlaceAbstractState_beginBasicBlock(&state, b);
        for (uint32_t i = 0; i < b->nodes.size && DFGAbstractInterpreter_execute(&state, i); i++) {
            for (uint32_t v = 0; v < VARIABLES; v++)
                DFGInPlaceAbstractState_atIndex(&state, v);
            for (uint32_t k = 0; k <= i; k++)
                DFGInPlaceAbstractState_forNode(&state, DFGNodeFlowProjection_of(b->nodes.data[k]));
        }
        DFGInPlaceAbstractState_reset(&state);
    }
    DFGInPlaceAbstractState_end(&state);
}
static _Thread_local bool anyArguments;
static void runOnce(Run *run)
{
    DFGGraph *g = &run->g;
    DFGInPlaceAbstractState state;
    DFGInPlaceAbstractState_init(&state, g);
    run->invalidated = false;
    run->concatenatedBytes = 0;
    for (uint32_t i = 0; i < OBJECTS; i++)
        run->objectStructure[i] = watched[run->frozenStructure[i]] ? run->frozenStructure[i] : dice(TextStructure);
    for (uint32_t i = 0; i < VARIABLES; i++)
        run->now[i] = anyArguments || !dice(5) ? randomReal() : i ? number((int32_t)dice(9) - 2) : (Real){ .form = Boxed, .what = Object, .object = dice(OBJECTS) };
    DFGBasicBlock *b = g->blocks.data[0];
    for (uint32_t blocks = 0; b && blocks < 40; blocks++) {
        CHECK(b->cfaHasVisited);
        DFGInPlaceAbstractState_beginBasicBlock(&state, b);
        DFGBasicBlock *next = NULL;
        for (uint32_t i = 0; i < b->nodes.size; i++) {
            DFGNode *n = b->nodes.data[i];
            const bool goesOn = DFGAbstractInterpreter_execute(&state, i);
            const Outcome outcome = step(run, n);
            if (outcome == Exits && goesOn && n->flags & NodeResultMask && DFGInPlaceAbstractState_forNode(&state, DFGNodeFlowProjection_of(n))->value != ValueEmpty) {
                fprintf(stderr, "D@%u %s leaves and was proved to be a constant\n", n->index, DFG_nodeNames[n->op]);
                CHECK(false);
            }
            if (outcome != GoesOn)
                break;
            CHECK(goesOn);
            steps++;
            if (b != g->blocks.data[0] || i >= run->initializedAt)
                look(run, &state, b, i);
            if (n->op == DFG_Jump)
                next = DFGNode_targetBlock(n);
            if (n->op == DFG_Branch) {
                const bool taken = truth(&run->nodes[DFGEdge_node(n->children.child[0])->index]);
                CHECK(b->cfaBranchDirection == DFG_TakeBoth || b->cfaBranchDirection == (taken ? DFG_TakeTrue : DFG_TakeFalse));
                next = taken ? DFGNode_branchData(n)->taken.block : DFGNode_branchData(n)->notTaken.block;
            }
        }
        DFGInPlaceAbstractState_reset(&state);
        b = next;
    }
    DFGInPlaceAbstractState_end(&state);
}

static void begin(void)
{
    static const char *const words[TEXTS] = { "undefined", "bigint", "boolean", "number", "string", "symbol", "object", "function", "", "ab", "AB", "aB1", "a" };
    static char single[256];
    for (uint32_t i = 0; i < TEXTS + 256; i++) {
        const bool isSingle = i >= TEXTS;
        if (isSingle)
            single[i - TEXTS] = (char)(i - TEXTS), singles[i - TEXTS] = &texts[i];
        letters[i] = (StringImpl){ .refCount = 2, .length = isSingle ? 1 : (uint32_t)strlen(words[i]), .data = isSingle ? &single[i - TEXTS] : words[i], .hashAndFlags = StringImpl_flagIs8Bit | (isSingle || i < TYPEOF_TEXTS ? StringImpl_flagIsAtom : 0) };
        texts[i].cell.type = StringType;
        texts[i].cell.flags = letters[i].hashAndFlags & StringImpl_flagIsAtom ? TypeInfoPerCellBit : 0;
        texts[i].fiber = (uintptr_t)&letters[i];
    }
    for (uint32_t i = 0; i < OBJECTS; i++)
        cells[i].cell.type = FinalObjectType;
    for (uint32_t i = 0; i < STRUCTURES; i++) {
        structures[i].typeInfoBlob = (uint32_t)(i == TextStructure ? StringType : FinalObjectType) << 8 | (i == 3 ? 8u : 0u);
        structures[i].classInfo = &objectClass;
    }
}
static void realValues(void *x, void *y)
{
    steps = constants = sharp = effects = invalidations = 0;
    memset(rowsRun, 0, sizeof rowsRun);
    memset(rowsMade, 0, sizeof rowsMade);
    memset(rowsFolded, 0, sizeof rowsFolded);
    const uint32_t graphs = getenv("GRAPHS") ? (uint32_t)atoi(getenv("GRAPHS")) : 6000;
    for (uint32_t round = 1; round <= graphs; round++) {
        Run run;
        seed = UINT64_C(0x9e3779b97f4a7c15) * round;
        makeGraph(&run);
        run.nodes = Arena_allocate(&run.arena, run.g.nodes.size * sizeof *run.nodes);
        DFG_performCFA(&run.g);
        askEverything(&run.g);
        for (int i = 0; i < 12; i++)
            runOnce(&run);
        Arena_end(&run.arena);
    }
    if (getenv("SHOW"))
        fprintf(stderr, "%u graphs, %u nodes run, %u constants found, %u sets of structures, %u effects, %u invalidations\n", graphs, steps, constants, sharp, effects, invalidations);
    for (uint32_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        if (getenv("SHOW") && (!rowsMade[i] || !rowsRun[i] || !rowsFolded[i]))
            fprintf(stderr, "%s: made %u, run %u, constant %u\n", DFG_nodeNames[rows[i].op], rowsMade[i], rowsRun[i], rowsFolded[i]);
        CHECK(graphs < 6000 || rowsRun[i]);
    }
    CHECK(steps > graphs * 10 && constants > graphs && sharp > graphs && effects > graphs / 4 && invalidations > graphs / 100);
}

static void runGraph(Run *run, uint32_t times)
{
    run->nodes = Arena_allocate(&run->arena, run->g.nodes.size * sizeof *run->nodes);
    DFG_performCFA(&run->g);
    askEverything(&run->g);
    while (times--)
        runOnce(run);
    Arena_end(&run->arena);
}
enum { CONSTANTS = 14 };
static uint32_t constantsFor(uint8_t use, JSValue list[CONSTANTS])
{
    static const double fractions[] = { 0, -0.0, 1, -1, 0.5, -0.5, 1.5, 2.5, -2.5, NAN, INFINITY, -INFINITY, 4294967297.0, 1e300 }, wholes[] = { 0, 1, -1, 7, 4294967296.0, 2251799813685247.0, -2251799813685248.0 };
    static const int32_t integers[] = { 0, 1, -1, 2, 7, 65, INT32_MAX, INT32_MIN };
    uint32_t count = 0;
    if (use == DoubleRepUse) {
        for (; count < 14; count++)
            list[count] = JSValue_fromDouble(purifyNaN(fractions[count]));
    } else if (use == Int52RepUse) {
        for (; count < 7; count++)
            list[count] = boxNumber(wholes[count]);
    } else if (use == Int32Use) {
        for (; count < 8; count++)
            list[count] = JSValue_fromInt32(integers[count]);
    } else {
        const JSValue all[] = { JSValue_fromInt32(0), JSValue_fromDouble(-0.0), JSValue_fromDouble(purifyNaN(NAN)), JSValue_fromDouble(0.5), JSValue_fromInt32(-1), ValueNull, ValueUndefined, ValueTrue, ValueFalse, cellValue(&cells[0].cell), cellValue(&cells[1].cell),
            cellValue(&texts[8].cell), cellValue(&texts[9].cell), cellValue(&texts[12].cell) };
        for (uint32_t i = 0; i < 14; i++) {
            if (!(speculationFromValue(all[i]) & ~DFG_typeFilterFor(use)))
                list[count++] = all[i];
        }
    }
    return count;
}
static DFGNode *constantFor(Run *run, DFGBasicBlock *b, uint8_t use, JSValue v)
{
    return add(run, b, use == DoubleRepUse ? DFG_DoubleConstant : use == Int52RepUse ? DFG_Int52Constant : DFG_JSConstant, (uintptr_t)DFGGraph_freeze(&run->g, v), NULL, 0, NULL, 0);
}
/// Every kind of the table with every pair of constants: folding gives what the node gives, or nothing.
static void everyConstant(void *u, void *w)
{
    uint32_t graphs = 0;
    for (uint32_t which = 0; which < sizeof rows / sizeof *rows; which++) {
        const Row *row = &rows[which];
        JSValue left[CONSTANTS], right[CONSTANTS];
        const uint32_t lefts = row->useA == NONE ? 1 : constantsFor(row->useA, left), rights = row->useB == NONE ? 1 : constantsFor(row->useB, right);
        for (uint32_t i = 0; i < lefts * rights * 4; i++) {
            Run run;
            seed = UINT64_C(0x9e3779b97f4a7c15) * (++graphs + 7);
            startGraph(&run, 1);
            DFGNode **arguments = firstBlock(&run);
            DFGBasicBlock *b = run.g.blocks.data[0];
            Pool pool = { 0 };
            DFGNode *x = row->useA == NONE ? NULL : constantFor(&run, b, row->useA, left[i / 4 % lefts]), *y = row->useB == NONE ? NULL : constantFor(&run, b, row->useB, right[i / 4 / lefts]);
            addRow(&run, b, &pool, which, x, y, infoFor(row));
            add(&run, b, DFG_Return, 0, constant(&run, b, ValueNull), UntypedUse, NULL, 0);
            endGraph(&run, arguments);
            runGraph(&run, 2);
        }
    }
    CHECK(graphs > 10000);
}
/// Every kind that takes any value, behind a check of each kind of value: what is folded out of the kinds alone.
static void everyKind(void *u, void *w)
{
    static const DFGUseKind known[] = { UntypedUse, NumberUse, Int32Use, RealNumberUse, MiscUse, OtherUse, BooleanUse, NotCellUse, CellUse, CellOrOtherUse, ObjectUse, StringUse, StringOrOtherUse, ObjectOrOtherUse };
    for (uint32_t which = 0; which < sizeof rows / sizeof *rows; which++) {
        if (rows[which].useA != UntypedUse && rows[which].useA != NotCellNorBigIntUse)
            continue;
        for (uint32_t k = 0; k < 14 * 3; k++) {
            Run run;
            seed = UINT64_C(0x9e3779b97f4a7c15) * (which * 64 + k + 11);
            startGraph(&run, 1);
            DFGNode **arguments = firstBlock(&run);
            DFGBasicBlock *b = run.g.blocks.data[0];
            Pool pool = { 0 };
            DFGNode *children[ARGUMENTS];
            for (uint32_t v = 0; v < ARGUMENTS; v++) {
                children[v] = b->variablesAtTail[v] = add(&run, b, DFG_GetLocal, (uintptr_t)run.variables[v], arguments[v], UntypedUse, NULL, 0);
                add(&run, b, DFG_Check, 0, children[v], known[v ? dice(14) : k % 14], NULL, 0);
            }
            addRow(&run, b, &pool, which, children[0], rows[which].useB == NONE ? NULL : children[dice(2)], infoFor(&rows[which]));
            add(&run, b, DFG_Return, 0, constant(&run, b, ValueNull), UntypedUse, NULL, 0);
            endGraph(&run, arguments);
            anyArguments = true;
            runGraph(&run, 60);
            anyArguments = false;
        }
    }
}
/// A constant that is an object, whose layout is watched, over three blocks: made, effect, invalidation point. The second block does not touch the variable that holds it.
static void constantCell(void *u, void *w)
{
    Run run;
    seed = 5;
    startGraph(&run, 4);
    run.frozenStructure[0] = 0;
    DFGNode **arguments = firstBlock(&run);
    DFGBasicBlock *b[4];
    DFGNode *again = NULL;
    for (uint32_t i = 0; i < 4; i++)
        b[i] = run.g.blocks.data[i];
    DFGNode *object = constant(&run, b[0], cellValue(&cells[0].cell));
    b[0]->variablesAtTail[ARGUMENTS] = add(&run, b[0], DFG_SetLocal, (uintptr_t)run.variables[ARGUMENTS], object, UntypedUse, NULL, 0);
    for (uint32_t i = 1; i < 4; i++) {
        laterBlock(&run, b[i]);
        add(&run, b[i - 1], DFG_Jump, (uintptr_t)b[i], NULL, 0, NULL, 0);
        connect(&run, b[i - 1], b[i]);
        if (i == 1)
            add(&run, b[1], DFG_ValueNegate, 0, constant(&run, b[1], cellValue(&cells[1].cell)), UntypedUse, NULL, 0);
        if (i == 2)
            again = constant(&run, b[2], cellValue(&cells[0].cell));
    }
    DFGNode *load = b[3]->variablesAtTail[ARGUMENTS] = add(&run, b[3], DFG_GetLocal, (uintptr_t)run.variables[ARGUMENTS], b[3]->variablesAtHead[ARGUMENTS], UntypedUse, NULL, 0);
    add(&run, b[3], DFG_InvalidationPoint, 0, NULL, 0, NULL, 0);
    add(&run, b[3], DFG_Return, 0, load, UntypedUse, NULL, 0);
    endGraph(&run, arguments);
    DFG_performCFA(&run.g);
    DFGInPlaceAbstractState s;
    DFGInPlaceAbstractState_init(&s, &run.g);
    DFGInPlaceAbstractState_beginBasicBlock(&s, b[1]);
    CHECK(DFGStructureAbstractValue_onlyStructure(&DFGInPlaceAbstractState_atIndex(&s, ARGUMENTS)->structure) == &structures[0]);
    DFGInPlaceAbstractState_reset(&s);
    DFGInPlaceAbstractState_beginBasicBlock(&s, b[2]);
    DFGAbstractValue clobbered = DFGInPlaceAbstractState_variables(&s)[ARGUMENTS];
    CHECK(DFGStructureAbstractValue_isClobbered(&clobbered.structure));
    run.objectStructure[0] = 3;
    Real concrete = { .what = Object, .object = 0 };
    CHECK(lies(&run, &concrete, &clobbered));
    clobbered.arrayModes = arrayModesFromStructure(&structures[0]);
    CHECK(!lies(&run, &concrete, &clobbered));
    CHECK(DFGAbstractInterpreter_execute(&s, 0));
    CHECK(DFGStructureAbstractValue_isClobbered(&DFGInPlaceAbstractState_forNode(&s, DFGNodeFlowProjection_of(again))->structure));
    DFGInPlaceAbstractState_reset(&s);
    DFGInPlaceAbstractState_beginBasicBlock(&s, b[3]);
    for (uint32_t i = 0; i < 2; i++) {
        CHECK(DFGAbstractInterpreter_execute(&s, i));
        const DFGStructureAbstractValue *set = &DFGInPlaceAbstractState_forNode(&s, DFGNodeFlowProjection_of(load))->structure;
        CHECK(i ? DFGStructureAbstractValue_onlyStructure(set) == &structures[0] : DFGStructureAbstractValue_isClobbered(set));
    }
    DFGInPlaceAbstractState_reset(&s);
    DFGInPlaceAbstractState_end(&s);
    Arena_end(&run.arena);
}

static void ssaPhi(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 7;
    startGraph(&run, 3);
    DFGGraph *g = &run.g;
    g->form = DFG_SSA;
    g->operands = (DFGOperandCounts){ 0 };
    Vector_for(&g->blocks, i) {
        DFGBasicBlock *b = g->blocks.data[i];
        b->ssa = Arena_allocate(&run.arena, sizeof *b->ssa);
    }
    DFGBasicBlock *entry = g->blocks.data[0], *join = g->blocks.data[1], *exitBlock = g->blocks.data[2];
    run.frozenStructure[0] = 0;
    JSValue expected = cellValue(&cells[0].cell);
    DFGNode *input = constant(&run, entry, expected);
    DFGNode *phi = add(&run, join, DFG_Phi, 0, NULL, 0, NULL, 0);
    DFGNode_setResult(phi, NodeResultJS);
    add(&run, entry, DFG_Upsilon, (uintptr_t)phi, input, UntypedUse, NULL, 0);
    DFGNode *string = constant(&run, entry, cellValue(&texts[9].cell));
    DFGNode *index = constant(&run, entry, JSValue_fromInt32(0));
    DFGNode *tuple = add(&run, entry, DFG_StringIteratorNext, 0, string, StringUse, index, Int32Use);
    DFGNode *extracted = add(&run, join, DFG_ExtractFromTuple, 1, tuple, UntypedUse, NULL, 0);
    DFGNode_setResult(extracted, NodeResultInt32);
    add(&run, entry, DFG_Jump, (uintptr_t)join, NULL, 0, NULL, 0);
    connect(&run, entry, join);
    add(&run, join, DFG_Jump, (uintptr_t)exitBlock, NULL, 0, NULL, 0);
    connect(&run, join, exitBlock);
    add(&run, exitBlock, DFG_Return, 0, phi, UntypedUse, NULL, 0);
    DFGNodeFlowProjection shadow = DFGNodeFlowProjection_shadowOf(phi), result = DFGNodeFlowProjection_of(phi);
    Vector_append(&run.arena, &entry->ssa->liveAtTail, shadow);
    Vector_append(&run.arena, &join->ssa->liveAtHead, shadow);
    Vector_append(&run.arena, &join->ssa->liveAtTail, result);
    Vector_append(&run.arena, &exitBlock->ssa->liveAtHead, result);
    Vector_append(&run.arena, &entry->ssa->liveAtTail, DFGNodeFlowProjection_of(tuple));
    Vector_append(&run.arena, &join->ssa->liveAtHead, DFGNodeFlowProjection_of(tuple));
    Vector_append(&run.arena, &join->ssa->liveAtTail, DFGNodeFlowProjection_of(extracted));
    endGraph(&run, NULL);
    CHECK(DFG_performCFA(g));
    CHECK(exitBlock->cfaHasVisited);
    CHECK(join->ssa->valuesAtHead[0].value.value == expected);
    CHECK(exitBlock->ssa->valuesAtHead[0].value.value == expected);
    DFGInPlaceAbstractState state;
    DFGInPlaceAbstractState_init(&state, g);
    DFGInPlaceAbstractState_beginBasicBlock(&state, entry);
    CHECK(DFGInPlaceAbstractState_hasClearedAbstractState(&state, result));
    CHECK(DFGAbstractInterpreter_execute(&state, 0));
    CHECK(DFGAbstractInterpreter_execute(&state, 1));
    CHECK(!DFGInPlaceAbstractState_hasClearedAbstractState(&state, result));
    DFGAbstractValue *v = DFGInPlaceAbstractState_forNode(&state, shadow);
    CHECK(DFGStructureAbstractValue_onlyStructure(&v->structure) == &structures[0]);
    DFGAbstractInterpreter_observeTransitions(&state, 1, &(DFGTransition){ &structures[0], &structures[1] }, 1);
    CHECK(DFGStructureAbstractValue_contains(&v->structure, &structures[1]));
    DFGInPlaceAbstractState_reset(&state);
    DFGInPlaceAbstractState_beginBasicBlock(&state, join);
    CHECK(!DFGInPlaceAbstractState_hasClearedAbstractState(&state, DFGNodeFlowProjection_of(tuple)));
    CHECK(DFGInPlaceAbstractState_forTupleNode(&state, tuple, 1)->type == SpecInt32Only);
    DFGInPlaceAbstractState_reset(&state);
    DFGInPlaceAbstractState_end(&state);
    DFGAtTailAbstractState_init(&state, g);
    DFGAtTailAbstractState_initializeTo(&state, entry);
    CHECK(!DFGInPlaceAbstractState_hasClearedAbstractState(&state, result));
    CHECK(DFGInPlaceAbstractState_hasClearedAbstractState(&state, DFGNodeFlowProjection_of(input)));
    CHECK(DFGInPlaceAbstractState_forNode(&state, shadow)->value == expected);
    CHECK(DFGInPlaceAbstractState_forTupleNode(&state, tuple, 0)->type == SpecString);
    CHECK(!DFGInPlaceAbstractState_hasClearedAbstractState(&state, DFGNodeFlowProjection_of(tuple)));
    CHECK(DFGInPlaceAbstractState_forTupleNode(&state, tuple, 1)->type == SpecInt32Only);
    DFGAtTailAbstractState_initializeTo(&state, join);
    CHECK(DFGInPlaceAbstractState_hasClearedAbstractState(&state, shadow));
    CHECK(!DFGInPlaceAbstractState_hasClearedAbstractState(&state, result));
    CHECK(DFGInPlaceAbstractState_forNode(&state, DFGNodeFlowProjection_of(extracted))->type == SpecInt32Only);
    CHECK(DFGInPlaceAbstractState_forNode(&state, result)->value == expected);
    Arena_end(&run.arena);
}

static void stringResults(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 9;
    startGraph(&run, 1);
    Real a = text(9), b = text(11), empty = text(8), minusOne = number(-1), result, rope, atom;
    DFGNode node = { .op = DFG_MakeRope };
    CHECK(stepOfRow(&run, &node, &a, &b, &rope) == GoesOn);
    CHECK(kindOf(&rope) == SpecStringUnresolvedVar);
    CHECK(textLength(rope.value) == 5 && !memcmp(textLetters(rope.value), "abaB1", 5));
    CHECK(stepOfRow(&run, &node, &empty, &a, &result) == GoesOn && result.value == a.value);
    node.op = DFG_MakeAtomString;
    CHECK(stepOfRow(&run, &node, &a, &b, &atom) == GoesOn && kindOf(&atom) == SpecStringIdent);
    node.op = DFG_ToUpperCase;
    CHECK(stepOfRow(&run, &node, &atom, NULL, &result) == GoesOn);
    CHECK(textLength(result.value) == 5 && !memcmp(textLetters(result.value), "ABAB1", 5));
    node.op = DFG_StringAt;
    CHECK(stepOfRow(&run, &node, &rope, &minusOne, &result) == GoesOn && result.value == text(TEXTS + '1').value);
    node.op = DFG_StringValueOf;
    CHECK(stepOfRow(&run, &node, &rope, NULL, &result) == GoesOn && result.value == rope.value);
    CHECK(stepOfRow(&run, &node, &minusOne, NULL, &result) == Exits);
    node.op = DFG_StringFromCodePoint;
    CHECK(stepOfRow(&run, &node, &minusOne, NULL, &result) == Exits);
    Real invalid = number(0x110000);
    CHECK(stepOfRow(&run, &node, &invalid, NULL, &result) == Exits);
    Real digits = madeText(&run, " 12 ", 4, false);
    CHECK(textNumber(&run, digits.value) == 12);
    CHECK(textNumber(&run, text(TEXTS + ' ').value) == 0);
    CHECK(isnan(textNumber(&run, a.value)));
    DFGBasicBlock *block = run.g.blocks.data[0];
    DFGNode *input = constant(&run, block, digits.value);
    DFGNode *bitNot = add(&run, block, DFG_ValueBitNot, 0, input, UntypedUse, NULL, 0);
    run.nodes = Arena_allocate(&run.arena, run.g.nodes.size * sizeof *run.nodes);
    run.nodes[input->index] = digits;
    uint32_t before = effects;
    CHECK(step(&run, bitNot) == GoesOn && run.nodes[bitNot->index].value == JSValue_fromInt32(-13));
    CHECK(effects == before);
    Real valid = number(65);
    CHECK(stepOfRow(&run, &node, &valid, NULL, &result) == GoesOn && result.value == text(TEXTS + 'A').value);
    Arena_end(&run.arena);
}

static void typedArrayResults(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 11;
    startGraph(&run, 1);
    DFGGraph *g = &run.g;
    DFGBasicBlock *block = g->blocks.data[0];
    DFGNode *base = constant(&run, block, cellValue(&cells[0].cell));
    DFGNode *index = constant(&run, block, JSValue_fromInt32(0));
    Vector_append(&run.arena, &g->varArgChildren, DFGEdge_make(base, CellUse));
    Vector_append(&run.arena, &g->varArgChildren, DFGEdge_make(index, Int32Use));
    DFGMultiByValData data = { .arrayMode = DFGArrayMode_make(Array_AnyTypedArray, Array_NonArray, Array_InBounds, Array_AsIs, Array_Read) };
    DFGNode *read = DFGGraph_addVarArgNode(g, DFG_MultiGetByVal, origin, (uintptr_t)&data, 0, 0, 2);
    DFGBasicBlock_append(g, block, read);
    DFGInPlaceAbstractState state;
    DFGInPlaceAbstractState_init(&state, g);
    DFGInPlaceAbstractState_beginBasicBlock(&state, block);
    CHECK(DFGAbstractInterpreter_execute(&state, 0));
    CHECK(DFGAbstractInterpreter_execute(&state, 1));
    const ArrayModes modes[] = { BigInt64ArrayMode, BigUint64ArrayMode | Uint32ArrayMode, Int8ArrayMode };
    const SpeculatedType expected[] = { SpecBigInt, SpecBigInt | SpecBytecodeNumber, SpecBytecodeNumber };
    for (uint32_t i = 0; i < 3; i++) {
        data.arrayModes = modes[i];
        CHECK(DFGAbstractInterpreter_execute(&state, 2));
        CHECK(DFGInPlaceAbstractState_forNode(&state, DFGNodeFlowProjection_of(read))->type == expected[i]);
    }
    DFGInPlaceAbstractState_reset(&state);
    DFGInPlaceAbstractState_end(&state);
    Arena_end(&run.arena);
}

static Outcome binaryProbe(Run *run, DFGNodeType op, Real left, Real right, Real *result)
{
    DFGBasicBlock *b = run->g.blocks.data[0];
    DFGNode *a = constant(run, b, ValueUndefined), *c = constant(run, b, ValueUndefined);
    DFGNode *node = add(run, b, op, 0, a, UntypedUse, c, UntypedUse);
    run->nodes = Arena_allocate(&run->arena, run->g.nodes.size * sizeof *run->nodes);
    run->nodes[a->index] = left;
    run->nodes[c->index] = right;
    Outcome outcome = step(run, node);
    if (outcome == GoesOn)
        *result = run->nodes[node->index];
    return outcome;
}

static void primitiveBinary(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 13;
    startGraph(&run, 1);
    uint32_t before = effects;
    Real result;
    CHECK(binaryProbe(&run, DFG_ValueAdd, text(9), text(12), &result) == GoesOn);
    CHECK(effects == before);
    CHECK(result.what == Text && textLength(result.value) == 3 && !memcmp(textLetters(result.value), "aba", 3));
    CHECK(binaryProbe(&run, DFG_ValueAdd, text(9), number(1), &result) == GoesOn);
    CHECK(result.what == Text && textLength(result.value) == 3 && !memcmp(textLetters(result.value), "ab1", 3));
    CHECK(binaryProbe(&run, DFG_ValueSub, text(9), number(1), &result) == GoesOn && isnan(plain(&result)));
    CHECK(binaryProbe(&run, DFG_ValueBitAnd, text(TEXTS + '3'), number(1), &result) == GoesOn && plain(&result) == 1);
    CHECK(effects == before);
    binaryProbe(&run, DFG_ValueAdd, (Real){ .what = Object }, number(1), &result);
    CHECK(effects == before + 1);
    run.concatenatedBytes = maxConcatenatedBytes - 2;
    CHECK(binaryProbe(&run, DFG_ValueAdd, text(12), text(12), &result) == GoesOn);
    CHECK(binaryProbe(&run, DFG_ValueAdd, result, result, &result) == Unmodeled);
    CHECK(run.concatenatedBytes == maxConcatenatedBytes);
    Arena_end(&run.arena);
}

static void bigExits(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 17;
    startGraph(&run, 1);
    Real big = { .what = Big, .whole = 3 }, result;
    CHECK(binaryProbe(&run, DFG_ValueSub, big, number(1), &result) == Exits);
    CHECK(binaryProbe(&run, DFG_ValueAdd, number(1), big, &result) == Exits);
    CHECK(binaryProbe(&run, DFG_ValueBitURShift, big, big, &result) == Exits);
    CHECK(binaryProbe(&run, DFG_ValueSub, big, big, &result) == GoesOn && result.what == Big && !truth(&result));
    CHECK(binaryProbe(&run, DFG_ValueBitLShift, big, big, &result) == GoesOn && result.what == Big && result.whole == 24);
    CHECK(bigBinary(&result, DFG_ValueDiv, 1, 0) == Exits);
    CHECK(bigBinary(&result, DFG_ValueMod, 1, 0) == Exits);
    CHECK(bigBinary(&result, DFG_ValuePow, 2, -1) == Exits);
    CHECK(bigBinary(&result, DFG_ValueAdd, INT32_MAX, 1) == Unmodeled);
    CHECK(binaryProbe(&run, DFG_ValueAdd, big, text(12), &result) == GoesOn);
    CHECK(result.what == Text && textLength(result.value) == 2 && !memcmp(textLetters(result.value), "3a", 2));
    Arena_end(&run.arena);
}

static void bigTruth(void *u, void *w)
{
    (void)u, (void)w;
    seed = 19;
    Real zero = { .what = Big }, one = { .what = Big, .whole = 1 }, copy = one;
    for (uint32_t i = 0; i < 16; i++) {
        CHECK(!truth(&zero) && truth(&one) && truth(&copy));
        CHECK(strictlyEqual(&one, &copy, false) && !strictlyEqual(&one, &zero, false));
    }
}

static void scopeLiveness(void *u, void *w)
{
    (void)w;
    Run run;
    seed = 23;
    startGraph(&run, 2);
    DFGGraph *g = &run.g;
    g->form = DFG_SSA;
    DFGBasicBlock *entry = g->blocks.data[0], *use = g->blocks.data[1];
    entry->ssa = Arena_allocate(&run.arena, sizeof *entry->ssa);
    use->ssa = Arena_allocate(&run.arena, sizeof *use->ssa);
    DFGNode *callee = add(&run, entry, DFG_GetCallee, 0, NULL, 0, NULL, 0);
    DFGNode *scope = add(&run, entry, DFG_GetScope, 0, callee, CellUse, NULL, 0);
    DFGNode *birth = add(&run, entry, DFG_NewFunction, 0, scope, KnownCellUse, NULL, 0);
    add(&run, entry, DFG_Jump, (uintptr_t)use, NULL, 0, NULL, 0);
    connect(&run, entry, use);
    DFGNode *read = add(&run, use, DFG_GetScope, 0, birth, CellUse, NULL, 0);
    DFGNodeAbstractValuePair live[2] = { { .node = DFGNodeFlowProjection_of(birth) }, { .node = DFGNodeFlowProjection_of(scope) } };
    DFGAbstractValue_setType(&live[0].value, g, SpecFunction);
    DFGAbstractValue_setType(&live[1].value, g, SpecFinalObject);
    use->ssa->valuesAtHead = use->ssa->valuesAtTail = live;
    use->cfaHasVisited = use->cfaDidFinish = true;
    for (uint32_t count = 1; count <= 2; count++) {
        use->ssa->valuesAtHeadCount = use->ssa->valuesAtTailCount = count;
        DFGInPlaceAbstractState state;
        if (u) {
            DFGAtTailAbstractState_init(&state, g);
            DFGAtTailAbstractState_initializeTo(&state, use);
        } else {
            DFGInPlaceAbstractState_init(&state, g);
            DFGInPlaceAbstractState_beginBasicBlock(&state, entry);
            DFGAbstractValue_setType(DFGInPlaceAbstractState_forNode(&state, live[1].node), g, SpecFinalObject);
            DFGInPlaceAbstractState_reset(&state);
            DFGInPlaceAbstractState_beginBasicBlock(&state, use);
        }
        CHECK(DFGAbstractInterpreter_executeEffects(&state, UINT32_MAX, read));
        CHECK(DFGInPlaceAbstractState_forNode(&state, DFGNodeFlowProjection_of(read))->type == (count == 1 ? SpecObjectOther : SpecFinalObject));
        DFGInPlaceAbstractState_end(&state);
    }
    Arena_end(&run.arena);
}

static void unvisitedTail(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 29;
    startGraph(&run, 1);
    run.g.form = DFG_SSA;
    DFGBasicBlock *block = run.g.blocks.data[0];
    block->ssa = Arena_allocate(&run.arena, sizeof *block->ssa);
    block->cfaHasVisited = block->cfaDidFinish = true;
    DFGInPlaceAbstractState state;
    DFGInPlaceAbstractState_init(&state, &run.g);
    DFGInPlaceAbstractState_initializeCFA(&state);
    DFGInPlaceAbstractState_end(&state);
    DFGAtTailAbstractState_init(&state, &run.g);
    DFGAtTailAbstractState_initializeTo(&state, block);
    CHECK(!block->cfaHasVisited && !block->cfaDidFinish && !state.isValid);
    Arena_end(&run.arena);
}

static void comparisonWithNaN(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 31;
    startGraph(&run, 1);
    Real object = { .what = Object }, nan = number(NAN);
    const DFGNodeType ops[] = { DFG_CompareEq, DFG_CompareLess, DFG_CompareLessEq, DFG_CompareGreater, DFG_CompareGreaterEq };
    for (uint32_t i = 0; i < 50; i++) {
        uint32_t before = effects;
        CHECK(compares(&run, ops[i % 5], &object, &nan) != Yes);
        CHECK(compares(&run, ops[i % 5], &nan, &object) != Yes);
        CHECK(effects == before + 2);
    }
    Arena_end(&run.arena);
}

static void arrayStructure(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 37;
    startGraph(&run, 1);
    DFGGraph *g = &run.g;
    DFGBasicBlock *block = g->blocks.data[0];
    DFGNode *target = constant(&run, block, cellValue(&cells[0].cell));
    DFGNode *size = constant(&run, block, JSValue_fromInt32(4));
    Vector_append(&run.arena, &g->varArgChildren, DFGEdge_make(target, CellUse));
    Vector_append(&run.arena, &g->varArgChildren, DFGEdge_make(target, CellUse));
    Vector_append(&run.arena, &g->varArgChildren, DFGEdge_make(size, Int32Use));
    Structure shapes[2] = { 0 };
    for (uint32_t i = 0; i < 2; i++) {
        shapes[i].typeInfoBlob = ((i ? DerivedArrayType : ArrayType) << 8) | IsArray | ContiguousShape;
        DFGNode *array = DFGGraph_addVarArgNode(g, DFG_Construct, origin, 0, 0, 0, 3);
        DFGNode_convertToNewArrayWithSizeAndStructure(g, array, &shapes[i]);
        CHECK(DFGNode_structure(array) == &shapes[i] && DFGEdge_node(array->children.child[0]) == size);
        DFGBasicBlock_append(g, block, array);
        add(&run, block, DFG_IsCellWithType, DerivedArrayType | (DerivedArrayType << 8), array, CellUse, NULL, 0);
    }
    DFGInPlaceAbstractState state;
    DFGInPlaceAbstractState_init(&state, g);
    DFGInPlaceAbstractState_beginBasicBlock(&state, block);
    CHECK(DFGAbstractInterpreter_execute(&state, 0));
    CHECK(DFGAbstractInterpreter_execute(&state, 1));
    for (uint32_t i = 0; i < 2; i++) {
        uint32_t index = 2 + 2 * i;
        CHECK(DFGAbstractInterpreter_execute(&state, index));
        CHECK(DFGAbstractInterpreter_execute(&state, index + 1));
        CHECK(DFGInPlaceAbstractState_forNode(&state, DFGNodeFlowProjection_of(block->nodes.data[index + 1]))->value == (i ? ValueTrue : ValueFalse));
        CHECK(DFGInPlaceAbstractState_forNode(&state, DFGNodeFlowProjection_of(block->nodes.data[index]))->type == (i ? SpecDerivedArray : SpecArray));
    }
    DFGInPlaceAbstractState_reset(&state);
    DFGInPlaceAbstractState_end(&state);
    Arena_end(&run.arena);
}

static unsigned binaryBits = 1, octalBits = 3, hexBits = 4;
static void radixInteger(void *u, void *w)
{
    (void)w;
    Run run;
    seed = 41;
    startGraph(&run, 1);
    unsigned bits = *(const unsigned *)u;
    char prefix = bits == 1 ? 'b' : bits == 3 ? 'O' : 'x';
    static const struct { uint64_t input; double expected; } cases[] = {
        { (UINT64_C(1) << 57) + 17, 0x1p57 + 32 },
        { (UINT64_C(1) << 57) + 15, 0x1p57 },
        { (UINT64_C(1) << 57) + 16, 0x1p57 },
        { (UINT64_C(1) << 57) + 48, 0x1p57 + 64 },
        { (UINT64_C(1) << 53) - 1, 0x1p53 - 1 },
        { (UINT64_C(1) << 53) + 1, 0x1p53 },
        { (UINT64_C(1) << 53) + 3, 0x1p53 + 4 },
        { UINT64_MAX, 0x1p64 },
    };
    for (uint32_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        uint64_t value = cases[i].input;
        char digits[68], *start = digits + sizeof digits;
        while (value) {
            *--start = "0123456789abcdef"[value & ((1u << bits) - 1)];
            value >>= bits;
        }
        *--start = '0';
        *--start = prefix;
        *--start = '0';
        Real input = madeText(&run, start, (uint32_t)(digits + sizeof digits - start), false);
        CHECK(textNumber(&run, input.value) == cases[i].expected);
    }
    char large[1030];
    memset(large, '0', sizeof large);
    large[1] = prefix;
    large[2] = '1';
    uint32_t length = 3 + 120 / bits;
    large[length - 1 - 67 / bits] = (char)('0' + (1u << (67 % bits)));
    CHECK(textNumber(&run, madeText(&run, large, length, false).value) == 0x1p120);
    large[length - 1] = '1';
    CHECK(textNumber(&run, madeText(&run, large, length, false).value) == 0x1.0000000000001p120);
    CHECK(textNumber(&run, madeText(&run, large, sizeof large, false).value) == INFINITY);
    large[sizeof large - 1] = 'z';
    CHECK(isnan(textNumber(&run, madeText(&run, large, sizeof large, false).value)));
    Arena_end(&run.arena);
}

static void radixBitNot(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 43;
    startGraph(&run, 1);
    static const char digits[] = "0x200000000000011";
    Real value = madeText(&run, digits, sizeof digits - 1, false);
    DFGBasicBlock *block = run.g.blocks.data[0];
    DFGNode *input = constant(&run, block, value.value);
    DFGNode *op = add(&run, block, DFG_ValueBitNot, 0, input, UntypedUse, NULL, 0);
    run.nodes = Arena_allocate(&run.arena, run.g.nodes.size * sizeof *run.nodes);
    run.nodes[input->index] = value;
    CHECK(step(&run, op) == GoesOn && run.nodes[op->index].value == JSValue_fromInt32(-33));
    Arena_end(&run.arena);
}

static void shortVarargs(void *u, void *w)
{
    (void)u, (void)w;
    Run run;
    seed = 47;
    startGraph(&run, 1);
    DFGGraph *g = &run.g;
    DFGNode *input = constant(&run, g->blocks.data[0], ValueNull);
    Vector_append(&run.arena, &g->varArgChildren, DFGEdge_make(input, Int32Use));
    DFGNode *empty = DFGGraph_addVarArgNode(g, DFG_CheckVarargs, origin, 0, 0, 0, 0);
    DFGNode *one = DFGGraph_addVarArgNode(g, DFG_CheckVarargs, origin, 0, 0, 0, 1);
    run.nodes = Arena_allocate(&run.arena, g->nodes.size * sizeof *run.nodes);
    run.nodes[input->index] = primitive(ValueNull);
    CHECK(step(&run, empty) == GoesOn);
    CHECK(step(&run, one) == CheckFails);
    run.nodes[input->index] = number(1);
    CHECK(step(&run, one) == GoesOn);
    Arena_end(&run.arena);
}

static void addAll(void)
{
    Test_add("array structure", arrayStructure, NULL, NULL);
    Test_add("binary integer", radixInteger, &binaryBits, NULL);
    Test_add("octal integer", radixInteger, &octalBits, NULL);
    Test_add("hex integer", radixInteger, &hexBits, NULL);
    Test_add("radix bitnot", radixBitNot, NULL, NULL);
    Test_add("short varargs", shortVarargs, NULL, NULL);
    Test_add("unvisited tail", unvisitedTail, NULL, NULL);
    Test_add("comparison with NaN", comparisonWithNaN, NULL, NULL);
    Test_add("primitive binary", primitiveBinary, NULL, NULL);
    Test_add("BigInt exits", bigExits, NULL, NULL);
    Test_add("BigInt truth", bigTruth, NULL, NULL);
    Test_add("SSA scope", scopeLiveness, NULL, NULL);
    Test_add("tail scope", scopeLiveness, &origin, NULL);
    Test_add("typed array result unions", typedArrayResults, NULL, NULL);
    Test_add("concrete string results", stringResults, NULL, NULL);
    Test_add("SSA phi at block boundaries", ssaPhi, NULL, NULL);
    Test_add("real values", realValues, NULL, NULL);
    Test_add("every constant", everyConstant, NULL, NULL);
    Test_add("every kind", everyKind, NULL, NULL);
    Test_add("a constant that is an object", constantCell, NULL, NULL);
}
int main(int argc, char **argv)
{
    begin();
    return Test_main(argc, argv, addAll);
}
